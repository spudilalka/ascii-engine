// Loaded only by the benchmark process. No engine build changes are required.
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <wayland-client.h>

#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <map>
#include <set>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>
#include <time.h>
#include <unistd.h>

namespace {
template <typename T>
T symbol(const char* name)
{
    return reinterpret_cast<T>(dlsym(RTLD_NEXT, name));
}

long long timestamp(clockid_t clock = CLOCK_MONOTONIC)
{
    timespec time{};
    clock_gettime(clock, &time);
    return time.tv_sec * 1'000'000'000LL + time.tv_nsec;
}

FILE* trace()
{
    static FILE* output = [] {
        const auto* path = std::getenv("ASCII_BENCH_TRACE");
        FILE* stream = path ? std::fopen(path, "w") : nullptr;
        if (stream)
            std::setvbuf(stream, nullptr, _IOFBF, 64 * 1024);
        return stream;
    }();
    // The engine exits normally after SIGTERM. stdio flushes at process exit.
    return output;
}

void counter(const char* kind)
{
    if (auto* stream = trace())
        std::fprintf(stream, "%s %lld\n", kind, timestamp());
}

struct Query {
    GLuint name{};
    unsigned surface{};
    const char* event{};
    long long frame{};
    bool pending{};
};

struct Timer {
    std::array<Query, 32> queries{};
    PFNGLBEGINQUERYEXTPROC begin{};
    PFNGLENDQUERYEXTPROC end{};
    PFNGLGETQUERYOBJECTUIVEXTPROC available{};
    PFNGLGETQUERYOBJECTUI64VEXTPROC result{};
    unsigned next{};
    Query* active{};
    bool checked{}, supported{};

    void initialize()
    {
        checked = true;
        GLint extensions{};
        glGetIntegerv(GL_NUM_EXTENSIONS, &extensions);
        for (GLint i = 0; i < extensions; ++i) {
            const auto* extension = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, i));
            supported |= extension && std::strcmp(extension, "GL_EXT_disjoint_timer_query") == 0;
        }
        if (!supported)
            return;
        const auto gen = reinterpret_cast<PFNGLGENQUERIESEXTPROC>(eglGetProcAddress("glGenQueriesEXT"));
        begin = reinterpret_cast<PFNGLBEGINQUERYEXTPROC>(eglGetProcAddress("glBeginQueryEXT"));
        end = reinterpret_cast<PFNGLENDQUERYEXTPROC>(eglGetProcAddress("glEndQueryEXT"));
        available = reinterpret_cast<PFNGLGETQUERYOBJECTUIVEXTPROC>(eglGetProcAddress("glGetQueryObjectuivEXT"));
        result = reinterpret_cast<PFNGLGETQUERYOBJECTUI64VEXTPROC>(eglGetProcAddress("glGetQueryObjectui64vEXT"));
        supported = gen && begin && end && available && result;
        if (supported)
            for (auto& query : queries)
                gen(1, &query.name);
    }

    void start(unsigned surface, long long frame, const char* event)
    {
        if (!checked)
            initialize();
        if (!supported)
            return;
        GLint disjoint{};
        glGetIntegerv(GL_GPU_DISJOINT_EXT, &disjoint);
        if (disjoint) {
            counter("gpu_disjoint");
            for (auto& query : queries)
                query.frame = 0;
        }
        auto& query = queries[next];
        if (query.pending) {
            GLuint ready{};
            available(query.name, GL_QUERY_RESULT_AVAILABLE_EXT, &ready);
            if (!ready) {
                counter("gpu_late");
                return;
            }
            if (query.frame && !disjoint) {
                GLuint64 elapsed{};
                result(query.name, GL_QUERY_RESULT_EXT, &elapsed);
                if (auto* stream = trace())
                    std::fprintf(stream, "%s %lld %u %llu\n", query.event, query.frame, query.surface,
                                 static_cast<unsigned long long>(elapsed));
            }
        }
        query.surface = surface;
        query.event = event;
        query.frame = disjoint ? 0 : frame;
        query.pending = true;
        begin(GL_TIME_ELAPSED_EXT, query.name);
        active = &query;
        next = (next + 1) % queries.size();
    }

    void finish()
    {
        if (active) {
            end(GL_TIME_ELAPSED_EXT);
            active = nullptr;
        }
    }
} timer;

struct Uniform {
    GLint count{-1}, impulses{-1}, parameters{-1};
};

std::map<GLuint, Uniform> uniforms;
std::map<EGLSurface, unsigned> surfaces;
GLuint program{};
unsigned nextSurface{}, currentSurface{};
long long wallStart{}, cpuStart{};
bool drawing{};

bool inject()
{
    static const bool enabled = std::getenv("ASCII_BENCH_IMPULSES") != nullptr;
    return enabled;
}

// The replay supplies the shader with a fixed population of waves. It leaves the
// production Interaction state untouched and uses the same uniform interface.
void replayImpulses()
{
    if (!inject())
        return;
    const auto found = uniforms.find(program);
    if (found == uniforms.end())
        return;
    const auto& uniform = found->second;
    if (uniform.count < 0 || uniform.impulses < 0)
        return;
    std::array<float, 64> waves{};
    for (unsigned i = 0; i < 16; ++i) {
        waves[4 * i] = 100.f + 445.f * (i % 4);
        waves[4 * i + 1] = 95.f + 265.f * (i / 4);
        waves[4 * i + 2] = .15f + .14f * i;
        waves[4 * i + 3] = i % 4 == 0 ? -.60f : .55f;
    }
    glUniform1i(uniform.count, 16);
    glUniform3f(uniform.parameters, 170.f, 48.f, 72.f);
    glUniform4fv(uniform.impulses, 16, waves.data());
    counter("impulse_frame");
}

struct RegistryProbe {
    wl_registry* registry{};
    const wl_registry_listener* listener{};
    void* data{};
    std::set<uint32_t> outputs;
    bool removed{};
} registryProbe;

void registryGlobal(void*, wl_registry* registry, uint32_t name, const char* interface, uint32_t version)
{
    if (!std::strcmp(interface, "wl_output"))
        registryProbe.outputs.insert(name);
    registryProbe.listener->global(registryProbe.data, registry, name, interface, version);
}

void registryRemoved(void*, wl_registry* registry, uint32_t name)
{
    registryProbe.outputs.erase(name);
    registryProbe.listener->global_remove(registryProbe.data, registry, name);
}

struct PendingCallback {
    const wl_callback_listener* listener;
    void* data;
    unsigned surface;
};

std::map<wl_callback*, PendingCallback> callbacks;

void onFrame(void*, wl_callback* callback, uint32_t time)
{
    const auto found = callbacks.find(callback);
    if (found == callbacks.end())
        return;
    const auto record = found->second;
    callbacks.erase(found);
    static const auto* withheld = std::getenv("ASCII_BENCH_WITHHOLD");
    if (withheld && (std::strcmp(withheld, "all") == 0 ||
                     std::strtoul(withheld, nullptr, 10) == record.surface)) {
        if (auto* stream = trace())
            std::fprintf(stream, "withheld %lld %u\n", timestamp(), record.surface);
        return;
    }
    if (auto* stream = trace())
        std::fprintf(stream, "callback %lld %u\n", timestamp(), record.surface);
    record.listener->done(record.data, callback, time);
}
} // namespace

extern "C" EGLSurface eglCreatePlatformWindowSurface(EGLDisplay display, EGLConfig config, void* window,
                                                     const EGLAttrib* attributes)
{
    static auto real = symbol<decltype(&eglCreatePlatformWindowSurface)>("eglCreatePlatformWindowSurface");
    auto surface = real(display, config, window, attributes);
    if (surface != EGL_NO_SURFACE)
        surfaces.emplace(surface, ++nextSurface);
    return surface;
}

extern "C" EGLBoolean eglDestroySurface(EGLDisplay display, EGLSurface surface)
{
    static auto real = symbol<decltype(&eglDestroySurface)>("eglDestroySurface");
    surfaces.erase(surface);
    return real(display, surface);
}

extern "C" EGLBoolean eglMakeCurrent(EGLDisplay display, EGLSurface draw, EGLSurface read, EGLContext context)
{
    static auto real = symbol<decltype(&eglMakeCurrent)>("eglMakeCurrent");
    const auto start = timestamp();
    const auto ok = real(display, draw, read, context);
    if (ok) {
        const auto end = timestamp();
        const auto found = surfaces.find(draw);
        currentSurface = found != surfaces.end() ? found->second : 0;
        if (currentSurface)
            if (auto* stream = trace())
                std::fprintf(stream, "bind %lld %u %lld\n", end, currentSurface, end - start);
    }
    return ok;
}

extern "C" void glUseProgram(GLuint id)
{
    static auto real = symbol<decltype(&glUseProgram)>("glUseProgram");
    program = id;
    if (!drawing) {
        wallStart = timestamp();
        cpuStart = timestamp(CLOCK_THREAD_CPUTIME_ID);
    }
    real(id);
}

extern "C" GLint glGetUniformLocation(GLuint id, const GLchar* name)
{
    static auto real = symbol<decltype(&glGetUniformLocation)>("glGetUniformLocation");
    const auto location = real(id, name);
    counter("uniform_lookup");
    if (inject()) {
        if (std::strcmp(name, "count") == 0)
            uniforms[id].count = location;
        else if (std::strcmp(name, "impulses[0]") == 0)
            uniforms[id].impulses = location;
        else if (std::strcmp(name, "waveParams") == 0)
            uniforms[id].parameters = location;
    }
    return location;
}

extern "C" void glLinkProgram(GLuint id)
{
    static auto real = symbol<decltype(&glLinkProgram)>("glLinkProgram");
    uniforms.erase(id);
    counter("shader_link");
    real(id);
}

extern "C" void glDrawArrays(GLenum mode, GLint first, GLsizei count)
{
    static auto real = symbol<decltype(&glDrawArrays)>("glDrawArrays");
    static const bool split = std::getenv("ASCII_BENCH_SPLIT_GPU") != nullptr;
    const bool firstPass = !drawing;
    if (firstPass) {
        drawing = true;
        replayImpulses();
    }
    if (split || firstPass)
        timer.start(currentSurface, wallStart, !split ? "gpu" : firstPass ? "gpu_scene" : "gpu_glyph");
    real(mode, first, count);
    if (split)
        timer.finish();
}

extern "C" EGLBoolean eglSwapBuffers(EGLDisplay display, EGLSurface surface)
{
    static auto real = symbol<decltype(&eglSwapBuffers)>("eglSwapBuffers");
    timer.finish();
    const auto before = timestamp();
    const auto ok = real(display, surface);
    const auto end = timestamp();
    const auto cpu = timestamp(CLOCK_THREAD_CPUTIME_ID);
    const auto id = surfaces.find(surface);
    if (ok && id != surfaces.end())
        if (auto* stream = trace())
            std::fprintf(stream, "frame %lld %u %lld %lld %lld\n", end, id->second, wallStart,
                         cpu - cpuStart, end - before);
    drawing = false;
    return ok;
}

extern "C" void glTexImage2D(GLenum target, GLint level, GLint internalFormat, GLsizei width, GLsizei height,
                             GLint border, GLenum format, GLenum type, const void* pixels)
{
    static auto real = symbol<decltype(&glTexImage2D)>("glTexImage2D");
    counter("texture_alloc");
    if (pixels)
        counter("texture_upload");
    real(target, level, internalFormat, width, height, border, format, type, pixels);
}

extern "C" void glTexStorage2D(GLenum target, GLsizei levels, GLenum format, GLsizei width, GLsizei height)
{
    static auto real = symbol<decltype(&glTexStorage2D)>("glTexStorage2D");
    counter("texture_alloc");
    real(target, levels, format, width, height);
}

extern "C" void glTexSubImage2D(GLenum target, GLint level, GLint x, GLint y, GLsizei width, GLsizei height,
                                GLenum format, GLenum type, const void* pixels)
{
    static auto real = symbol<decltype(&glTexSubImage2D)>("glTexSubImage2D");
    if (pixels)
        counter("texture_upload");
    real(target, level, x, y, width, height, format, type, pixels);
}

extern "C" int connect(int fd, const sockaddr* address, socklen_t size)
{
    static auto real = symbol<decltype(&connect)>("connect");
    if (address && address->sa_family == AF_UNIX && size == sizeof(sockaddr_un)) {
        const auto* path = reinterpret_cast<const sockaddr_un*>(address)->sun_path;
        if (std::strstr(path, "/hypr/") && std::strstr(path, "/.socket.sock")) {
            if (std::getenv("ASCII_BENCH_CURSOR_15")) {
                using Clock = std::chrono::steady_clock;
                static thread_local auto next = Clock::now();
                std::this_thread::sleep_until(next);
                next = Clock::now() + std::chrono::milliseconds(67);
            }
            counter("cursor");
        }
    }
    return real(fd, address, size);
}

extern "C" int wl_proxy_add_listener(wl_proxy* proxy, void (**implementation)(void), void* data)
{
    static auto real = symbol<decltype(&wl_proxy_add_listener)>("wl_proxy_add_listener");
    if (std::getenv("ASCII_BENCH_REMOVE_OUTPUTS") && !registryProbe.registry &&
        std::strcmp(wl_proxy_get_class(proxy), "wl_registry") == 0) {
        registryProbe.registry = reinterpret_cast<wl_registry*>(proxy);
        registryProbe.listener = reinterpret_cast<const wl_registry_listener*>(implementation);
        registryProbe.data = data;
        static const wl_registry_listener replacement{registryGlobal, registryRemoved};
        return real(proxy, reinterpret_cast<void (**)(void)>(const_cast<wl_registry_listener*>(&replacement)),
                    nullptr);
    }
    if (currentSurface && std::strcmp(wl_proxy_get_class(proxy), "wl_callback") == 0) {
        Dl_info caller{};
        if (dladdr(__builtin_return_address(0), &caller) && std::strstr(caller.dli_fname, "/ascii-engine")) {
            callbacks.emplace(reinterpret_cast<wl_callback*>(proxy),
                              PendingCallback{reinterpret_cast<const wl_callback_listener*>(implementation),
                                              data, currentSurface});
            static const wl_callback_listener replacement{onFrame};
            return real(proxy, reinterpret_cast<void (**)(void)>(const_cast<wl_callback_listener*>(&replacement)),
                        nullptr);
        }
    }
    return real(proxy, implementation, data);
}

extern "C" int wl_display_dispatch_pending(wl_display* display)
{
    static auto real = symbol<decltype(&wl_display_dispatch_pending)>("wl_display_dispatch_pending");
    const auto result = real(display);
    static const auto* remove = std::getenv("ASCII_BENCH_REMOVE_OUTPUTS");
    if (result >= 0 && remove && registryProbe.registry && !registryProbe.removed && access(remove, F_OK) == 0) {
        registryProbe.removed = true;
        for (const auto id : registryProbe.outputs)
            registryProbe.listener->global_remove(registryProbe.data, registryProbe.registry, id);
    }
    return result;
}
