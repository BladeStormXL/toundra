#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "engine/casc/Bytes.h"

namespace Casc {

/**
 * The first row of a small text of a server (versions, cdns): names of columns with their types, then rows, all cut by '|'.
 *
 * @return the value of a column, empty when it is not there
 */
std::string_view FirstRowValue(std::string_view text, std::string_view column);

/** A build config or a CDN config: `name = value` on each line. It points into the text it was made of. */
class Config {
    public:
    explicit Config(std::string_view text);

    /// The words of a value, cut by spaces; none when it is not there.
    std::vector<std::string_view> Words(std::string_view name) const;
    /// The keys of a value. False when one of its words is no key.
    bool Keys(std::string_view name, std::vector<Key>& keys) const;

    private:
    std::vector<std::pair<std::string_view, std::string_view>> m_values;
};

} // namespace Casc
