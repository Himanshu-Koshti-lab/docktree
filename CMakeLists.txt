cmake_minimum_required(VERSION 3.21)
project(docktree VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 DBus Test)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB docktree_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM docktree_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(docktree_core STATIC ${docktree_sources})
target_include_directories(docktree_core PUBLIC src)
target_link_libraries(docktree_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus)
target_compile_options(docktree_core PUBLIC -Wall -Wextra)
target_compile_definitions(docktree_core PUBLIC DOCKTREE_VERSION="${PROJECT_VERSION}")

add_executable(docktree src/main.cpp src/resources.qrc)
target_link_libraries(docktree PRIVATE docktree_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
foreach(name docktree_tests backend_tests forward_tests window_tests)
  add_executable(${name} tests/${name}.cpp src/resources.qrc)
  target_link_libraries(${name} PRIVATE docktree_core Qt6::Test)
  add_test(NAME ${name} COMMAND ${name})
  set_tests_properties(${name} PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)
endforeach()

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS docktree RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/docktree.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/docktree.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/docktree)
# The bar widget; README.md says how to put it on the bar.
install(DIRECTORY plugin/himanshu.docktree DESTINATION ${CMAKE_INSTALL_DATADIR}/docktree/plugin)
