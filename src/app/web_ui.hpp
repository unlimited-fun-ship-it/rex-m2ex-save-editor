#pragma once

#include <string>

namespace savedit {
    // The browser UI document served at "/". Editable in isolation from the API.
    const std::string& web_ui_html();
}  // namespace savedit
