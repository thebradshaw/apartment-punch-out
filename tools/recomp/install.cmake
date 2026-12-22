# Copies a built module next to the program under the name it looks for.
file(READ "${NAME_FILE}" name)
configure_file("${MODULE}" "${OUT}/${name}" COPYONLY)
message(STATUS "Native module: ${OUT}/${name}")
