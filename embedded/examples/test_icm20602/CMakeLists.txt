cmake_minimum_required(VERSION 3.16.0)

# Diz ao compilador para procurar os componentes próprios em <raiz>/components.
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../../components")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(test_icm20602)
