#include "application.hpp"

static_assert(__cplusplus == 201703L, "AIWatch firmware requires C++17");

extern "C" void app_main()
{
    static aiwatch::Application application;
    application.start();
}
