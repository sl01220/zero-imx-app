#pragma once

#include <string>

namespace imx {

inline bool relocation_failure(int status) {
    return status == 0 || status == 502 || status == 530;
}

inline bool safe_to_replay(const std::string& method) {
    return method == "GET" || method == "HEAD";
}

// Update the server pointer on connection failure, but replay reads only.
// An unsuccessful response to a write does not tell us whether it committed.
template <typename Locate, typename Replay>
void recover_request(const std::string& method, int status, Locate locate, Replay replay) {
    if (!relocation_failure(status)) return;
    const std::string moved = locate();
    if (!moved.empty() && safe_to_replay(method)) replay(moved);
}

inline bool uncertain_write(const std::string& method, int status) {
    return !safe_to_replay(method) && (status == 0 || (status >= 500 && status <= 599));
}

}  // namespace imx
