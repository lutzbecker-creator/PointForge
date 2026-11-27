# Optionales Plugin: Python-Skripte. Wird nur gebaut, wenn eine Python-Entwicklungsumgebung (Header und python3xx.lib)
# gefunden wird; sonst fehlt nur diese Funktion, der Rest von PointForge bleibt unveraendert.
# Hinweis fuer Visual Studio: Python von python.org installieren (mit "Download debug binaries" ist NICHT noetig) und
# beim Konfigurieren ggf. -DPython3_ROOT_DIR=C:/Pfad/zu/Python angeben.
find_package(Python3 QUIET COMPONENTS Development.Embed)
if(NOT Python3_FOUND)
    message(WARNING "Python (Development.Embed) nicht gefunden: plugin_python wird NICHT gebaut. Python 64 Bit von python.org installieren (Header und Bibliotheken muessen dabei sein) und/oder PF_PYTHON_ROOT bzw. -DPython3_ROOT_DIR auf den Python-Ordner setzen.")
    return()
endif()
message(STATUS "plugin_python mit Python ${Python3_VERSION}")

pc_add_plugin(plugin_python
    SOURCES src/PythonModule.cpp src/PythonModule.h src/PyBridge.cpp src/PyBridge.h
    PRIVATE Qt6::Widgets Python3::Python)

if(WIN32)
    # Standard-Python-Ordner dieses Rechners (Ordner mit Lib\): Vorgabe, wenn in den Optionen nichts eingetragen ist.
    if(Python3_STDLIB)
        get_filename_component(_pf_pyhome "${Python3_STDLIB}" DIRECTORY)
        target_compile_definitions(plugin_python PRIVATE PF_PYTHON_HOME="${_pf_pyhome}")
    endif()
    # python3xx.dll neben die PointForge.exe kopieren, damit das Plugin sie findet.
    file(GLOB _pf_pydlls "${Python3_RUNTIME_LIBRARY_DIRS}/python3[0-9]*.dll")
    list(FILTER _pf_pydlls EXCLUDE REGEX "_d\\.dll$")
    if(_pf_pydlls)
        add_custom_command(TARGET plugin_python POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_pf_pydlls} ${CMAKE_BINARY_DIR}/bin/$<CONFIG>)
    endif()
endif()
