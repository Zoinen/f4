if(TARGET F4PsdDecoder)
    return()
endif()

set(_f4_psd_source "${CMAKE_CURRENT_LIST_DIR}/../src")
add_library(F4PsdDecoder STATIC
    "${_f4_psd_source}/psd.cpp"
    "${_f4_psd_source}/psd_p.h"
    "${_f4_psd_source}/microexif.cpp"
    "${_f4_psd_source}/scanlineconverter.cpp")
unset(_f4_psd_source)
set_target_properties(F4PsdDecoder PROPERTIES AUTOMOC ON POSITION_INDEPENDENT_CODE ON)
set_property(TARGET F4PsdDecoder PROPERTY F4_PSD_PACKAGE_DIR "${CMAKE_CURRENT_LIST_DIR}/..")
target_compile_definitions(F4PsdDecoder PRIVATE QT_STATICPLUGIN)
target_link_libraries(F4PsdDecoder PRIVATE Qt6::Gui)
