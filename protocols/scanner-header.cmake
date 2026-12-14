# Older upstream XML uses the C++ keyword "namespace" as an argument name.
# Rename this identifier in the generated header. The wire protocol is unaffected.
execute_process(COMMAND "${SCANNER}" client-header INPUT_FILE "${XML}" OUTPUT_VARIABLE header
                COMMAND_ERROR_IS_FATAL ANY)
string(REPLACE "char *namespace)" "char *namespace_name)" header "${header}")
string(REPLACE ", namespace);" ", namespace_name);" header "${header}")
file(WRITE "${OUTPUT}" "${header}")
