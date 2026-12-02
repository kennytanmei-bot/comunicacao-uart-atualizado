cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(aula10_uart)

if(CONFIG_AULA10_UART_ADAPTER)
  target_sources(app PRIVATE ../src/async_api/main.c ../src/async_api/uart_adapter.c)
else()
  target_sources(app PRIVATE ../src/echo_bot/main.c ../src/echo_bot/line.c)
endif()
