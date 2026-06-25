cmake_minimum_required(VERSION 3.5)

project(Test_RTC LANGUAGES C)

add_executable(Test_RTC helloworld.c)

set(INSTALL_DESTDIR "/tmp")

install(TARGETS Test_RTC
    RUNTIME DESTINATION "${INSTALL_DESTDIR}"
    BUNDLE DESTINATION "${INSTALL_DESTDIR}"
    LIBRARY DESTINATION "${INSTALL_DESTDIR}"
)
