// Copyright (C) 2025 ...

#ifndef FORM_STORAGE_STORAGE_READER_HPP
#define FORM_STORAGE_STORAGE_READER_HPP

#include "istorage.hpp"
#include "storage_utils.hpp"

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility> // for std::pair
#include <vector>

namespace form::detail::experimental {

  /// Safe to call concurrently. mutex_ protects the file, container and index caches; reads run
  /// outside it and are synchronized by the containers' own locks.
  class storage_reader : public i_storage_reader {
  public:
    storage_reader() = default;
    ~storage_reader() override = default;

    std::uint64_t get_index(
      token const& token,
      std::string const& id,
      form::experimental::config::tech_setting_config const& settings) override;
    void prime(token const& token,
               std::type_info const& type,
               form::experimental::config::tech_setting_config const& settings) override;
    std::vector<std::string> list_indices(
      token const& token, form::experimental::config::tech_setting_config const& settings) override;
    void read_container(token const& token,
                        void const** data,
                        std::type_info const& type,
                        form::experimental::config::tech_setting_config const& settings) override;
    std::vector<std::uint64_t> read_uint64_column(
      token const& token, form::experimental::config::tech_setting_config const& settings) override;
    std::vector<std::string> read_string_column(
      token const& token, form::experimental::config::tech_setting_config const& settings) override;
    std::optional<std::vector<std::pair<std::string, std::string>>> read_descriptor(
      std::string const& file_name, form::technology::major technology) override;

  private:
    /// Opens the file once. Called with mutex_ held.
    std::shared_ptr<i_storage_file> const& open_file(
      std::string const& file_name,
      form::technology::id technology,
      form::experimental::config::tech_setting_config const& settings);

    /// Finds or creates the token's container; the shared_ptr keeps it usable without the lock.
    std::shared_ptr<i_storage_read_container> container_for(
      token const& token, form::experimental::config::tech_setting_config const& settings);
    template <typename T>
    std::vector<T> read_column(token const& token,
                               form::experimental::config::tech_setting_config const& settings);
    /// Returns the container's index, built once and never modified afterwards.
    std::map<std::string, std::uint64_t> const& index_map(
      token const& token, form::experimental::config::tech_setting_config const& settings);

    std::map<std::string, std::shared_ptr<i_storage_file>> files_;
    std::unordered_map<std::pair<std::string, std::string>,
                       std::shared_ptr<i_storage_read_container>,
                       pair_hash>
      read_containers_;
    std::map<std::pair<std::string, std::string>, std::map<std::string, std::uint64_t>> index_maps_;

    std::mutex mutex_;
  };

} // namespace form::detail::experimental

#endif // FORM_STORAGE_STORAGE_READER_HPP
