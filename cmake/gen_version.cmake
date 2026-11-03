# 生成 exe 的版本资源（.rc）：把 git tag 与 6 位提交哈希写进文件属性。
# 用法: cmake -DSRC=<源码目录> -DOUT=<输出 .rc> -DTARGET_NAME=<目标名> -DEXE_NAME=<exe 文件名> -P gen_version.cmake
#
# 目的：右键 exe → 属性 → 详细信息，直接看到这一版是哪个 tag / 哪个提交，
# 免得对着 build\Release 里一堆同名 exe 猜"我刚才录的是哪一版"。

if(NOT DEFINED SRC OR NOT DEFINED OUT OR NOT DEFINED TARGET_NAME)
    message(FATAL_ERROR "需要 -DSRC= -DOUT= -DTARGET_NAME= -DEXE_NAME=")
endif()
if(NOT DEFINED EXE_NAME)
    set(EXE_NAME "${TARGET_NAME}.exe")
endif()

execute_process(
    COMMAND git rev-parse --short=6 HEAD
    WORKING_DIRECTORY "${SRC}"
    OUTPUT_VARIABLE GIT_HASH
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
    RESULT_VARIABLE hash_result)
if(NOT hash_result EQUAL 0 OR GIT_HASH STREQUAL "")
    set(GIT_HASH "unknown")
endif()

# 正好停在 tag 上就用 tag；否则 describe 给出 "<tag>-N-g<hash>"，两者都带上。
execute_process(
    COMMAND git describe --tags --exact-match HEAD
    WORKING_DIRECTORY "${SRC}"
    OUTPUT_VARIABLE GIT_TAG
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
    RESULT_VARIABLE tag_result)
if(NOT tag_result EQUAL 0 OR GIT_TAG STREQUAL "")
    execute_process(
        COMMAND git describe --tags --always
        WORKING_DIRECTORY "${SRC}"
        OUTPUT_VARIABLE GIT_TAG
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET)
endif()
if(GIT_TAG STREQUAL "")
    set(GIT_TAG "untagged")
endif()

# 工作区有改动就标一下，避免"看着像 tag 其实又改过"的误判。
# 只改版本戳自身的文件（CMakeLists.txt / cmake/）不算脏——那不是代码差异，
# 否则每次给一个"纯 tag 版"加戳都会自己把自己标脏。未跟踪文件也不看（build/ 之类）。
execute_process(
    COMMAND git status --porcelain --untracked-files=no
    WORKING_DIRECTORY "${SRC}"
    OUTPUT_VARIABLE dirty_output
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET)
set(DIRTY_SUFFIX "")
if(NOT dirty_output STREQUAL "")
    string(REPLACE "\n" ";" _dirty_lines "${dirty_output}")
    foreach(_line IN LISTS _dirty_lines)
        if(_line STREQUAL "")
            continue()
        endif()
        if(_line MATCHES "CMakeLists\\.txt" OR _line MATCHES "cmake/")
            continue()
        endif()
        set(DIRTY_SUFFIX "+dirty")
    endforeach()
endif()

set(DESCRIPTION "${TARGET_NAME}  ${GIT_TAG}  ${GIT_HASH}${DIRTY_SUFFIX}")

set(_template [==[
// 由 cmake/gen_version.cmake 生成，勿手改。
#include <windows.h>

VS_VERSION_INFO VERSIONINFO
 FILEVERSION 1,0,0,0
 PRODUCTVERSION 1,0,0,0
 FILEFLAGSMASK 0x3fL
 FILEFLAGS 0x0L
 FILEOS VOS_NT_WINDOWS32
 FILETYPE VFT_APP
 FILESUBTYPE 0x0L
BEGIN
    BLOCK "StringFileInfo"
    BEGIN
        BLOCK "040904b0"
        BEGIN
            VALUE "FileDescription", "@DESCRIPTION@"
            VALUE "FileVersion", "@GIT_HASH@"
            VALUE "ProductName", "@TARGET_NAME@"
            VALUE "ProductVersion", "@GIT_TAG@"
            VALUE "InternalName", "@TARGET_NAME@"
            VALUE "OriginalFilename", "@EXE_NAME@"
        END
    END
    BLOCK "VarFileInfo"
    BEGIN
        VALUE "Translation", 0x409, 1200
    END
END
]==])

string(CONFIGURE "${_template}" _content @ONLY)
if(EXISTS "${OUT}")
    file(READ "${OUT}" _existing)
    if(_existing STREQUAL _content)
        return()
    endif()
endif()
file(WRITE "${OUT}" "${_content}")
message(STATUS "版本资源: ${OUT} -> ${DESCRIPTION}")
