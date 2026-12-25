#pragma once
#include <cstddef>

enum class WifiKeyboardPage { Lower, Upper, Symbols, MoreSymbols };

namespace passport::wifi_keyboard {
// Control tokens are longer than one byte, so every printable ASCII character,
// including '<' and a space, can be entered without colliding with an action.
//
// Every page ends with the same five controls in the same slots. The keys form
// a ring, so the last slot sits right before the first character: letters and
// digits are always one UP press (plus OK) away from each other. Connect must
// never take that slot, or leaving the digits page lands on it instead.
inline constexpr std::size_t kControls = 5;
inline constexpr const char *lower[] = {
    "a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l",
    "m", "n", "o", "p", "q", "r", "s", "t", "u", "v", "w", "x",
    "y", "z", " ", "GO", "DEL", "ABC", "123",
};
inline constexpr const char *upper[] = {
    "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L",
    "M", "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X",
    "Y", "Z", " ", "GO", "DEL", "abc", "123",
};
inline constexpr const char *symbols[] = {
    "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "-", "_",
    ".", "@", "#", "$", "%", "&", "*", "!", "+", "=", "?", "/",
    ":", ";", "(", ")", "[", "]", " ", "GO", "DEL", "#+=", "abc",
};
inline constexpr const char *more[] = {
    "`", "~", "\\", "|", "{", "}", "^", "\"", "'", "<", ">", ",",
    " ", "GO", "DEL", "123", "abc",
};
struct Page { const char *const *keys; std::size_t count; };
template <std::size_t N> constexpr Page view(const char *const (&keys)[N]) {
    static_assert(N <= 35, "Wi-Fi keyboard exceeds its fixed widget budget");
    return {keys, N};
}
inline constexpr Page page(WifiKeyboardPage value) {
    switch (value) {
        case WifiKeyboardPage::Lower: return view(lower);
        case WifiKeyboardPage::Upper: return view(upper);
        case WifiKeyboardPage::Symbols: return view(symbols);
        case WifiKeyboardPage::MoreSymbols: return view(more);
    }
    return {nullptr, 0};
}
inline const char *key(WifiKeyboardPage value, std::size_t index) {
    const auto p = page(value);
    return index < p.count ? p.keys[index] : "";
}

enum class Control : std::size_t { Space, Connect, Delete, Case, Mode };
inline constexpr std::size_t control(WifiKeyboardPage value, Control slot) {
    return page(value).count - kControls + static_cast<std::size_t>(slot);
}
// Focus stays on the pressed slot, whose key now leads back to where it was.
inline constexpr std::size_t same_slot(WifiKeyboardPage from, std::size_t index, WifiKeyboardPage to) {
    return page(to).count - (page(from).count - index);
}

// The newest character stays readable so it can be checked, or recognized
// before it is deleted. Only the tail is drawn: a long password must not push
// that character out of the box.
template <std::size_t N>
void mask(char (&out)[N], const char *password, std::size_t length) {
    static_assert(N > 1, "mask needs room for one character");
    const std::size_t shown = length < N - 1 ? length : N - 1;
    for (std::size_t i = 0; i < shown; ++i) out[i] = '*';
    if (shown && password[length - 1] != ' ') out[shown - 1] = password[length - 1];
    out[shown] = '\0';
}
} // namespace passport::wifi_keyboard
