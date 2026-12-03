cmake_minimum_required(VERSION 3.18)
project(touchboost C)

add_library(touchboost SHARED touchboost.c)
target_link_libraries(touchboost log)
