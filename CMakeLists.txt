cmake_minimum_required(VERSION 3.16)

# ESP-IDF supplies project.cmake through IDF_PATH. Keeping this file small makes
# the repository usable from both idf.py and the ESP-IDF VS Code extension.
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(aiwatch)
