# Turns the neural network's file (src/network.nnue) into a C++ file
# with one big array, so that the network is part of every program and no extra file
# has to be kept beside it. Run by CMakeLists.txt:
#   cmake -DINPUT=... -DOUTPUT=... -P cmake/network.cmake
set(size 0)
set(numbers "0")
if(EXISTS "${INPUT}")
    file(SIZE "${INPUT}" size)
    file(READ "${INPUT}" hex HEX)
    # 8 bytes at a time, as one number (the lowest byte is the first).
    string(REGEX REPLACE "(..)(..)(..)(..)(..)(..)(..)(..)" "0x\\8\\7\\6\\5\\4\\3\\2\\1,\n" numbers "${hex}")
endif()
file(WRITE "${OUTPUT}" "#include <cstddef>\nextern const unsigned long long NETWORK_DATA[];\nextern const std::size_t NETWORK_SIZE;\n"
     "alignas(64) const unsigned long long NETWORK_DATA[] = {\n${numbers}};\nconst std::size_t NETWORK_SIZE = ${size};\n")
