#include "../src/view/imx/request_retry.h"

#include <cstdlib>
#include <iostream>
#include <string>

static void check(bool ok, const char* message) {
    if (!ok) { std::cerr << message << '\n'; std::exit(1); }
}

int main() {
    // Simulate a write committed on the old address whose response was lost.
    // Discovering a new address must not execute that write a second time.
    for (const std::string method : {"POST", "DELETE", "PUT", "PATCH"}) {
        for (const int status : {0, 502, 530}) {
            int committed = 1, discoveries = 0;
            imx::recover_request(method, status,
                [&] { ++discoveries; return std::string("new-server"); },
                [&](const std::string&) { ++committed; });
            check(discoveries == 1 && committed == 1, "an uncertain write was replayed");
            check(imx::uncertain_write(method, status), "write outcome was not marked unknown");
        }
    }
    // A read can still be recovered automatically from a relocated server.
    for (const std::string method : {"GET", "HEAD"}) {
        int sent = 0;
        std::string address;
        imx::recover_request(method, 0, [] { return std::string("new-server"); },
                             [&](const std::string& moved) { ++sent; address = moved; });
        check(sent == 1 && address == "new-server", "a read was not recovered");
        check(!imx::uncertain_write(method, 0), "a read was marked as an uncertain write");
        imx::recover_request(method, 502, [] { return std::string(); },
                             [&](const std::string&) { ++sent; });
        check(sent == 1, "retried without a new address");
    }
    check(imx::uncertain_write("POST", 500) && imx::uncertain_write("POST", 504),
          "server errors can leave a write outcome unknown");
    check(!imx::uncertain_write("POST", 429), "a rejected request should not be marked unknown");
    int discoveries = 0;
    imx::recover_request("POST", 400, [&] { ++discoveries; return std::string("new-server"); },
                         [](const std::string&) { std::abort(); });
    check(discoveries == 0 && !imx::uncertain_write("POST", 400), "ordinary errors should not trigger recovery");
    std::cout << "Request recovery checks passed\n";
}
