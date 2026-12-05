# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 purple-xmpp2 contributors
#
# GTest unit tests (no libpurple core, no network), label "unit".
# Add a test: tests/unit/test_<name>.c and one x2_unit_test() line below;
# extra arguments are additional sources compiled into the test.

function(x2_unit_test name)
    add_executable(test-${name} test_${name}.c ${ARGN})
    target_link_libraries(test-${name} PRIVATE x2core)
    target_include_directories(test-${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_features(test-${name} PRIVATE c_std_11)
    target_compile_options(test-${name} PRIVATE -Wall -Wextra)
    if(XMPP2_WERROR)
        target_compile_options(test-${name} PRIVATE -Werror)
    endif()
    add_test(NAME unit-${name} COMMAND test-${name})
    set_tests_properties(unit-${name} PROPERTIES LABELS unit TIMEOUT 10)
endfunction()

x2_unit_test(sid)
x2_unit_test(jid)
x2_unit_test(forward)
x2_unit_test(dedup)
x2_unit_test(carbon_parse)
x2_unit_test(mam_proto)
x2_unit_test(mam_muc)
x2_unit_test(smstate)
x2_unit_test(smresume)
x2_unit_test(store)
x2_unit_test(upload)
x2_unit_test(upload_http)
x2_unit_test(http_get)
x2_unit_test(inline_img)
x2_unit_test(styling)
x2_unit_test(receipt_parse)
x2_unit_test(migrate_map)
x2_unit_test(selfping)
x2_unit_test(bookmarks)
x2_unit_test(mds_proto)
x2_unit_test(pep_publish)
x2_unit_test(msg_order)
x2_unit_test(spam_proto)
x2_unit_test(srvmerge)
x2_unit_test(scram)
x2_unit_test(certbind)
x2_unit_test(csi)

# The X2Msg pipeline: real ext.c, msgctx.c and jutil.c against the module
# table and stubs in test_msgctx.c.
x2_unit_test(msgctx
    ${PROJECT_SOURCE_DIR}/src/ext/ext.c
    ${PROJECT_SOURCE_DIR}/src/ext/msgctx.c
    ${PROJECT_SOURCE_DIR}/src/jutil.c)
target_include_directories(test-msgctx PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_compile_definitions(test-msgctx PRIVATE
    PURPLE_PLUGINS X2_EXT_TEST_TABLE=x2_test_exts)
target_compile_options(test-msgctx PRIVATE -Wno-unused-parameter)
target_link_libraries(test-msgctx PRIVATE PkgConfig::LIBXML)
if(XMPP2_IDN)
    target_compile_definitions(test-msgctx PRIVATE USE_IDN)
    target_link_libraries(test-msgctx PRIVATE PkgConfig::LIBIDN)
endif()

# The carbons module inside the real pipeline, with stubbed IQ and delivery.
x2_unit_test(carbons
    ${PROJECT_SOURCE_DIR}/src/ext/carbons.c
    ${PROJECT_SOURCE_DIR}/src/ext/ext.c
    ${PROJECT_SOURCE_DIR}/src/ext/msgctx.c
    ${PROJECT_SOURCE_DIR}/src/jutil.c)
target_include_directories(test-carbons PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_compile_definitions(test-carbons PRIVATE
    PURPLE_PLUGINS X2_EXT_TEST_TABLE=x2_test_exts)
target_compile_options(test-carbons PRIVATE -Wno-unused-parameter)
target_link_libraries(test-carbons PRIVATE PkgConfig::LIBXML)
if(XMPP2_IDN)
    target_compile_definitions(test-carbons PRIVATE USE_IDN)
    target_link_libraries(test-carbons PRIVATE PkgConfig::LIBIDN)
endif()

x2_unit_test(replace)
x2_unit_test(fallback)

# The correction module inside the real pipeline, with stubbed delivery.
x2_unit_test(correct
    ${PROJECT_SOURCE_DIR}/src/ext/correct.c
    ${PROJECT_SOURCE_DIR}/src/ext/ext.c
    ${PROJECT_SOURCE_DIR}/src/ext/msgctx.c
    ${PROJECT_SOURCE_DIR}/src/jutil.c)
target_include_directories(test-correct PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_compile_definitions(test-correct PRIVATE
    PURPLE_PLUGINS X2_EXT_TEST_TABLE=x2_test_exts)
target_compile_options(test-correct PRIVATE -Wno-unused-parameter)
target_link_libraries(test-correct PRIVATE PkgConfig::LIBXML)
if(XMPP2_IDN)
    target_compile_definitions(test-correct PRIVATE USE_IDN)
    target_link_libraries(test-correct PRIVATE PkgConfig::LIBIDN)
endif()

# The message reference module (reactions, retraction, replies) next to the
# correction module whose log it shares, with stubbed delivery and notices.
x2_unit_test(msgref
    ${PROJECT_SOURCE_DIR}/src/ext/msgref.c
    ${PROJECT_SOURCE_DIR}/src/ext/msgref_retract.c
    ${PROJECT_SOURCE_DIR}/src/ext/msgref_text.c
    ${PROJECT_SOURCE_DIR}/src/ext/correct.c
    ${PROJECT_SOURCE_DIR}/src/ext/ext.c
    ${PROJECT_SOURCE_DIR}/src/ext/msgctx.c
    ${PROJECT_SOURCE_DIR}/src/jutil.c)
target_include_directories(test-msgref PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_compile_definitions(test-msgref PRIVATE
    PURPLE_PLUGINS X2_EXT_TEST_TABLE=x2_test_exts)
target_compile_options(test-msgref PRIVATE -Wno-unused-parameter)
target_link_libraries(test-msgref PRIVATE PkgConfig::LIBXML)
if(XMPP2_IDN)
    target_compile_definitions(test-msgref PRIVATE USE_IDN)
    target_link_libraries(test-msgref PRIVATE PkgConfig::LIBIDN)
endif()

x2_unit_test(msgref_parse)

# pidgin-xmpp2-ticks logic, built only with the Pidgin plugin. tickbuf runs
# on a plain GtkTextBuffer and needs no display.
if(TARGET x2ticks)
    x2_unit_test(tickmap)
    target_link_libraries(test-tickmap PRIVATE x2ticks)
    target_compile_options(test-tickmap PRIVATE -Wno-unused-parameter)
    x2_unit_test(tickbuf)
    target_link_libraries(test-tickbuf PRIVATE x2ticks)
endif()
