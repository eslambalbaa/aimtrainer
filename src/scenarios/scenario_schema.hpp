#pragma once

#include <nlohmann/json.hpp>

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <string>
#include <string_view>

namespace aim::scenarios {

using Json = nlohmann::json;

struct NumberRule {
    bool has_min = false;
    double min = 0.0;
    bool exclusive_min = false;
    bool has_max = false;
    double max = 0.0;
};

[[nodiscard]] bool is_valid_id(std::string_view text) noexcept;
[[nodiscard]] std::string join_path(std::string_view base, std::string_view key);

class SchemaChecker {
public:
    explicit SchemaChecker(std::string label);

    [[nodiscard]] bool ok() const noexcept { return error_.empty(); }
    [[nodiscard]] const std::string& error() const noexcept { return error_; }

    static NumberRule at_least(double min);
    static NumberRule above(double min);
    static NumberRule between(double min, double max);

    void fail(std::string message);

    [[nodiscard]] const Json* optional(const Json& object, std::string_view key) const;
    const Json* require(const Json& object, std::string_view key, std::string_view path);
    bool expect_object(const Json& value, std::string_view path);

    void allowed_keys(const Json& object, std::string_view path,
                      std::initializer_list<std::string_view> allowed);

    const Json* string_field(const Json& object, std::string_view key, std::string_view path,
                             bool required, bool allow_empty = true, bool id_pattern = false);

    const Json* enum_field(const Json& object, std::string_view key, std::string_view path,
                           bool required, std::initializer_list<std::string_view> allowed);

    const Json* number_field(const Json& object, std::string_view key, std::string_view path,
                             bool required, const NumberRule& rule = NumberRule{});

    const Json* integer_field(const Json& object, std::string_view key, std::string_view path,
                              bool required,
                              std::int64_t min_value = std::numeric_limits<std::int64_t>::min(),
                              std::int64_t max_value = std::numeric_limits<std::int64_t>::max());

    const Json* bool_field(const Json& object, std::string_view key, std::string_view path,
                           bool required);

    bool vec_value(const Json& value, std::string_view field, std::size_t count);

    const Json* vec_field(const Json& object, std::string_view key, std::string_view path,
                          std::size_t count, bool required);

    const Json* string_array_field(const Json& object, std::string_view key, std::string_view path);

    const Json* vec_array_field(const Json& object, std::string_view key, std::string_view path,
                                std::size_t vec_count);

    const Json* number_map_field(const Json& object, std::string_view key, std::string_view path);

private:
    std::string label_;
    std::string error_;
};

void validate_scenario_schema(const Json& root, SchemaChecker& checker);
void validate_playlist_schema(const Json& root, SchemaChecker& checker);

} // namespace aim::scenarios
