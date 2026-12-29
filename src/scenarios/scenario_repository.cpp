#include "core/i_scenario.hpp"

#include "scenario_parser.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace aim {
namespace {

constexpr std::uint64_t kFnvOffsetBasis = 14695981039346656037ull;
constexpr std::uint64_t kFnvPrime = 1099511628211ull;

std::uint64_t fnv1a64(std::string_view bytes) noexcept {
    std::uint64_t hash = kFnvOffsetBasis;
    for (char ch : bytes) {
        hash ^= static_cast<std::uint64_t>(static_cast<unsigned char>(ch));
        hash *= kFnvPrime;
    }
    return hash;
}

Status read_file_bytes(const std::filesystem::path& path, std::string& out) {
    std::error_code ec;
    const bool exists = std::filesystem::exists(path, ec);
    if (ec) {
        return Status::error(ErrorCode::IoError,
                             "cannot inspect '" + path.string() + "': " + ec.message());
    }
    if (!exists) {
        return Status::error(ErrorCode::NotFound, "'" + path.string() + "' does not exist");
    }
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return Status::error(ErrorCode::IoError, "cannot open '" + path.string() + "'");
    }
    file.seekg(0, std::ios::end);
    const std::streamoff size = file.tellg();
    if (size < 0) {
        return Status::error(ErrorCode::IoError,
                             "cannot determine size of '" + path.string() + "'");
    }
    file.seekg(0, std::ios::beg);
    out.resize(static_cast<std::size_t>(size));
    if (size > 0 && !file.read(out.data(), static_cast<std::streamsize>(size))) {
        return Status::error(ErrorCode::IoError, "failed to read '" + path.string() + "'");
    }
    return Status::ok_status();
}

Status list_json_files(const std::filesystem::path& dir, std::vector<std::string>& out_names) {
    out_names.clear();
    std::error_code ec;
    const bool exists = std::filesystem::exists(dir, ec);
    if (ec) {
        return Status::error(ErrorCode::IoError,
                             "cannot inspect '" + dir.string() + "': " + ec.message());
    }
    if (!exists) {
        return Status::error(ErrorCode::NotFound, "directory '" + dir.string() + "' not found");
    }
    const bool is_dir = std::filesystem::is_directory(dir, ec);
    if (ec || !is_dir) {
        return Status::error(ErrorCode::NotFound, "'" + dir.string() + "' is not a directory");
    }
    std::filesystem::directory_iterator iterator(
        dir, std::filesystem::directory_options::skip_permission_denied, ec);
    if (ec) {
        return Status::error(ErrorCode::IoError,
                             "cannot enumerate '" + dir.string() + "': " + ec.message());
    }
    const std::filesystem::directory_iterator end;
    while (iterator != end) {
        const std::filesystem::directory_entry& entry = *iterator;
        std::error_code entry_ec;
        if (entry.is_regular_file(entry_ec) && !entry_ec &&
            entry.path().extension().string() == ".json") {
            out_names.push_back(entry.path().filename().string());
        }
        iterator.increment(ec);
        if (ec) {
            return Status::error(ErrorCode::IoError,
                                 "cannot enumerate '" + dir.string() + "': " + ec.message());
        }
    }
    std::sort(out_names.begin(), out_names.end());
    return Status::ok_status();
}

struct FileRecord {
    std::filesystem::file_time_type last_write{};
    std::uintmax_t file_size = 0;
    std::uint64_t content_hash = 0;
    std::string id;
    std::string pending_duplicate_id;
    bool valid = false;
};

void read_file_metadata(const std::filesystem::path& path, FileRecord& record) {
    std::error_code ec;
    const auto write_time = std::filesystem::last_write_time(path, ec);
    if (!ec) {
        record.last_write = write_time;
    }
    ec.clear();
    const auto size = std::filesystem::file_size(path, ec);
    if (!ec) {
        record.file_size = size;
    }
}

template <typename Definition, typename ParseFn>
void load_directory_all(const std::filesystem::path& dir,
                        std::map<std::string, Definition>& definitions,
                        std::map<std::string, FileRecord>& records, std::vector<Error>& errors,
                        ParseFn&& parse_fn, std::string_view kind) {
    definitions.clear();
    records.clear();
    std::vector<std::string> names;
    const Status scan = list_json_files(dir, names);
    if (!scan.ok()) {
        errors.push_back(Error{scan.code(), scan.message()});
        return;
    }
    for (const std::string& name : names) {
        const std::filesystem::path path = dir / name;
        std::string bytes;
        Status read = read_file_bytes(path, bytes);
        if (!read.ok()) {
            errors.push_back(Error{read.code(), read.message()});
            continue;
        }
        const std::uint64_t hash = fnv1a64(bytes);
        auto parsed = parse_fn(path, bytes, hash);
        FileRecord record;
        record.content_hash = hash;
        read_file_metadata(path, record);
        if (!parsed.ok()) {
            errors.push_back(Error{parsed.error().code, parsed.error().message});
            records.emplace(name, std::move(record));
            continue;
        }
        Definition definition = std::move(parsed.value());
        if (definitions.find(definition.id) != definitions.end()) {
            errors.push_back(Error{ErrorCode::ValidationFailed, path.string() + ": duplicate " +
                                                                    std::string(kind) + " id '" +
                                                                    definition.id + "'"});
            record.pending_duplicate_id = definition.id;
            records.emplace(name, std::move(record));
            continue;
        }
        record.id = definition.id;
        record.pending_duplicate_id.clear();
        record.valid = true;
        definitions.emplace(definition.id, std::move(definition));
        records.emplace(name, std::move(record));
    }
}

template <typename Definition, typename ParseFn>
void poll_directory(const std::filesystem::path& dir,
                    std::map<std::string, Definition>& definitions,
                    std::map<std::string, FileRecord>& records,
                    std::vector<std::string>& modified_ids, std::vector<std::string>& errors,
                    ParseFn&& parse_fn, std::string_view kind) {
    std::vector<std::string> names;
    const Status scan = list_json_files(dir, names);
    if (!scan.ok()) {
        errors.push_back(scan.message());
        return;
    }
    const std::set<std::string> seen(names.begin(), names.end());
    std::set<std::string> freed_ids;
    for (auto it = records.begin(); it != records.end();) {
        if (seen.find(it->first) == seen.end()) {
            if (it->second.valid) {
                definitions.erase(it->second.id);
                freed_ids.insert(it->second.id);
                modified_ids.push_back(it->second.id);
            }
            it = records.erase(it);
        } else {
            ++it;
        }
    }

    for (const std::string& name : names) {
        const std::filesystem::path path = dir / name;
        std::string bytes;
        Status read = read_file_bytes(path, bytes);
        if (!read.ok()) {
            errors.push_back(read.message());
            continue;
        }
        const std::uint64_t hash = fnv1a64(bytes);
        const auto record_it = records.find(name);
        const bool retry_duplicate =
            record_it != records.end() && !record_it->second.pending_duplicate_id.empty() &&
            definitions.find(record_it->second.pending_duplicate_id) == definitions.end();
        if (record_it != records.end() && record_it->second.content_hash == hash &&
            !retry_duplicate) {
            continue;
        }
        auto parsed = parse_fn(path, bytes, hash);
        FileRecord next = record_it != records.end() ? record_it->second : FileRecord{};
        next.content_hash = hash;
        read_file_metadata(path, next);
        if (!parsed.ok()) {
            errors.push_back(parsed.error().message);
            next.pending_duplicate_id.clear();
            records[name] = std::move(next);
            continue;
        }
        Definition definition = std::move(parsed.value());
        const std::string new_id = definition.id;
        const bool same_file_update =
            record_it != records.end() && record_it->second.valid && record_it->second.id == new_id;
        if (definitions.find(new_id) != definitions.end() && !same_file_update) {
            errors.push_back(path.string() + ": duplicate " + std::string(kind) + " id '" + new_id +
                             "'");
            next.pending_duplicate_id = new_id;
            records[name] = std::move(next);
            continue;
        }
        if (record_it != records.end() && record_it->second.valid &&
            record_it->second.id != new_id) {
            definitions.erase(record_it->second.id);
            freed_ids.insert(record_it->second.id);
            modified_ids.push_back(record_it->second.id);
        }
        next.id = new_id;
        next.pending_duplicate_id.clear();
        next.valid = true;
        definitions[new_id] = std::move(definition);
        records[name] = std::move(next);
        modified_ids.push_back(new_id);
    }

    // If an ID was freed mid-loop (e.g. a file changed its ID), promote any waiting duplicate file.
    if (!freed_ids.empty()) {
        for (const std::string& name : names) {
            const auto record_it = records.find(name);
            if (record_it == records.end() || record_it->second.pending_duplicate_id.empty()) {
                continue;
            }
            if (definitions.find(record_it->second.pending_duplicate_id) != definitions.end()) {
                continue;
            }
            const std::filesystem::path path = dir / name;
            std::string bytes;
            if (!read_file_bytes(path, bytes).ok()) {
                continue;
            }
            const std::uint64_t hash = fnv1a64(bytes);
            auto parsed = parse_fn(path, bytes, hash);
            if (!parsed.ok()) {
                continue;
            }
            Definition definition = std::move(parsed.value());
            const std::string new_id = definition.id;
            if (definitions.find(new_id) != definitions.end()) {
                continue;
            }
            if (record_it->second.valid && record_it->second.id != new_id) {
                definitions.erase(record_it->second.id);
                modified_ids.push_back(record_it->second.id);
            }
            record_it->second.content_hash = hash;
            read_file_metadata(path, record_it->second);
            record_it->second.id = new_id;
            record_it->second.pending_duplicate_id.clear();
            record_it->second.valid = true;
            definitions[new_id] = std::move(definition);
            modified_ids.push_back(new_id);
        }
    }
}

Status combine_errors(const std::vector<Error>& errors) {
    if (errors.empty()) {
        return Status::ok_status();
    }
    std::string message;
    for (const Error& error : errors) {
        if (!message.empty()) {
            message += '\n';
        }
        message += error.message;
    }
    return Status::error(errors.front().code, std::move(message));
}

class ScenarioRepository final : public IScenarioRepository {
public:
    Status initialize(const std::filesystem::path& scenarios_dir,
                      const std::filesystem::path& playlists_dir) override {
        scenarios_dir_ = scenarios_dir;
        playlists_dir_ = playlists_dir;
        std::vector<Error> errors;
        load_directory_all(scenarios_dir_, scenarios_, scenario_files_, errors,
                           scenarios::parse_scenario_content, "scenario");
        load_directory_all(playlists_dir_, playlists_, playlist_files_, errors,
                           scenarios::parse_playlist_content, "playlist");
        return combine_errors(errors);
    }

    Status reload_all() override {
        std::vector<Error> errors;
        load_directory_all(scenarios_dir_, scenarios_, scenario_files_, errors,
                           scenarios::parse_scenario_content, "scenario");
        load_directory_all(playlists_dir_, playlists_, playlist_files_, errors,
                           scenarios::parse_playlist_content, "playlist");
        return combine_errors(errors);
    }

    HotReloadEvent poll_hot_reload() override {
        HotReloadEvent event;
        poll_directory(scenarios_dir_, scenarios_, scenario_files_, event.modified_scenario_ids,
                       event.errors, scenarios::parse_scenario_content, "scenario");
        poll_directory(playlists_dir_, playlists_, playlist_files_, event.modified_playlist_ids,
                       event.errors, scenarios::parse_playlist_content, "playlist");
        return event;
    }

    std::vector<ScenarioDefinition> list_scenarios() const override {
        std::vector<ScenarioDefinition> result;
        result.reserve(scenarios_.size());
        for (const auto& entry : scenarios_) {
            result.push_back(entry.second);
        }
        return result;
    }

    Result<ScenarioDefinition> find_scenario(std::string_view id) const override {
        const auto it = scenarios_.find(std::string(id));
        if (it == scenarios_.end()) {
            return Result<ScenarioDefinition>(ErrorCode::NotFound,
                                              "scenario '" + std::string(id) + "' not found");
        }
        return Result<ScenarioDefinition>(it->second);
    }

    std::vector<PlaylistDefinition> list_playlists() const override {
        std::vector<PlaylistDefinition> result;
        result.reserve(playlists_.size());
        for (const auto& entry : playlists_) {
            result.push_back(entry.second);
        }
        return result;
    }

    Result<PlaylistDefinition> find_playlist(std::string_view id) const override {
        const auto it = playlists_.find(std::string(id));
        if (it == playlists_.end()) {
            return Result<PlaylistDefinition>(ErrorCode::NotFound,
                                              "playlist '" + std::string(id) + "' not found");
        }
        return Result<PlaylistDefinition>(it->second);
    }

    Status validate_scenario_file(const std::filesystem::path& path) const override {
        std::string bytes;
        Status read = read_file_bytes(path, bytes);
        if (!read.ok()) {
            return read;
        }
        auto parsed = scenarios::parse_scenario_content(path, bytes, fnv1a64(bytes));
        if (!parsed.ok()) {
            return Status::error(parsed.error().code, parsed.error().message);
        }
        return Status::ok_status();
    }

private:
    std::filesystem::path scenarios_dir_;
    std::filesystem::path playlists_dir_;
    std::map<std::string, ScenarioDefinition> scenarios_;
    std::map<std::string, PlaylistDefinition> playlists_;
    std::map<std::string, FileRecord> scenario_files_;
    std::map<std::string, FileRecord> playlist_files_;
};

} // namespace

std::unique_ptr<IScenarioRepository> create_scenario_repository() {
    return std::make_unique<ScenarioRepository>();
}

} // namespace aim
