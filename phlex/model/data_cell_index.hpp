#ifndef PHLEX_MODEL_DATA_CELL_INDEX_HPP
#define PHLEX_MODEL_DATA_CELL_INDEX_HPP

#include "phlex/model/fwd.hpp"
#include "phlex/model/identifier.hpp"
#include "phlex/model/layer_path.hpp"
#include "phlex/phlex_model_export.hpp"

#include <cstddef>
#include <initializer_list>
#include <iosfwd>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace phlex {
  class PHLEX_MODEL_EXPORT data_cell_index : public std::enable_shared_from_this<data_cell_index> {
  public:
    static data_cell_index_ptr job();

    using hash_type = std::size_t;
    /// The child layer must have a valid, non-empty identifier as its name.
    data_cell_index_ptr make_child(std::string layer_name, std::size_t data_cell_number) const;
    experimental::identifier const& layer_name() const noexcept;
    experimental::layer_path layer_path() const;
    bool layer_path_ends_with(experimental::layer_path const& layer_path_suffix) const noexcept;
    std::size_t depth() const noexcept;
    data_cell_index_ptr parent(experimental::identifier const& layer_name) const;
    data_cell_index_ptr parent(experimental::layer_path const& ancestor_path) const noexcept;
    data_cell_index_ptr parent() const noexcept;
    bool has_parent() const noexcept;
    std::size_t number() const;
    std::size_t hash() const noexcept;
    std::size_t layer_hash() const noexcept;
    bool operator==(data_cell_index const& other) const;
    bool operator<(data_cell_index const& other) const;

    std::string to_string() const;
    std::string to_string_this_layer() const;

    friend std::ostream& operator<<(std::ostream& os, data_cell_index const& id);

  private:
    data_cell_index();
    explicit data_cell_index(data_cell_index_ptr parent,
                             std::size_t i,
                             experimental::identifier layer_name);
    data_cell_index_ptr parent_{nullptr};
    std::size_t number_{-1ull};
    experimental::identifier layer_name_;
    std::size_t layer_hash_;
    std::size_t depth_{};
    hash_type hash_{0};
  };

  PHLEX_MODEL_EXPORT std::ostream& operator<<(std::ostream& os, data_cell_index const& id);
}

namespace std {
  template <>
  struct hash<phlex::data_cell_index> {
    std::size_t operator()(phlex::data_cell_index const& id) const noexcept { return id.hash(); }
  };
}

#endif // PHLEX_MODEL_DATA_CELL_INDEX_HPP
