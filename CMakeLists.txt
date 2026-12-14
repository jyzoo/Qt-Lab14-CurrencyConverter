cmake_minimum_required(VERSION 3.21)
project(CurrencyConverter VERSION 1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(Qt6 6.2 REQUIRED COMPONENTS Widgets Network)

qt_add_executable(CurrencyConverter
    main.cpp
    mainwindow.cpp mainwindow.h
    ratesdata.cpp ratesdata.h
    ratesclient.cpp ratesclient.h
    exchangeio.cpp exchangeio.h
)
target_link_libraries(CurrencyConverter PRIVATE Qt6::Widgets Qt6::Network)
