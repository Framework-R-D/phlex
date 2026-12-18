#include "core/cell_index.hpp"
#include "core/container_naming.hpp"
#include "core/placement.hpp"
#include "core/product_identity.hpp"
#include "core/technology.hpp"
#include "core/token.hpp"
#include "form/cell_conversion.hpp"
#include "form/config.hpp"
#include "form/form_reader.hpp"
#include "form/form_source_type_registry.hpp"
#include "form/form_writer.hpp"
#include "form/product_with_name.hpp"
#include "persistence/ipersistence_reader.hpp"
#include "persistence/ipersistence_writer.hpp"
#include "persistence/navigation_catalog.hpp"
#include "persistence/navigation_naming.hpp"
#include "persistence/navigation_rows.hpp"
#include "persistence/persistence_reader.hpp"
#include "persistence/persistence_writer.hpp"
#include "phlex/model/data_cell_index.hpp"
#include "phlex/model/type_id.hpp"
#include "storage/descriptor.hpp"
#include "storage/factories.hpp"
#include "storage/istorage.hpp"
#include "storage/storage_associative_write_container.hpp"
#include "storage/storage_file.hpp"
#include "storage/storage_read_container.hpp"
#include "storage/storage_write_association.hpp"
#include "storage/storage_write_container.hpp"
#include "test_helpers.hpp"
#ifdef USE_ROOT_STORAGE
#include "root_storage/root_tbranch_read_container.hpp"
#include "root_storage/root_tbranch_write_container.hpp"
#include "root_storage/root_ttree_write_container.hpp"
#endif
#ifdef USE_RNTUPLE_STORAGE
#include "root_storage/root_rfield_read_container.hpp"
#include "root_storage/root_rfield_write_container.hpp"
#include "root_storage/root_rntuple_write_container.hpp"
#endif
#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <typeindex>
#include <typeinfo>
#include <utility>
#include <vector>

using namespace form::detail::experimental;

namespace {
  // Minimal i_persistence_writer that records how it was called, so FORM's "parse once / create
  // once / skip unconfigured" behavior can be checked without a storage backend.
  class spy_persistence_writer : public i_persistence_writer {
  public:
    int create_calls = 0;
    std::vector<std::string> created_containers;
    std::vector<std::string> written_containers;
    std::vector<product_identity> written_products;
    int commit_calls = 0;

    void configure_tech_settings(
      form::experimental::config::tech_setting_config const& /*settings*/) override
    {
    }

    void create_containers(
      std::vector<std::pair<placement, std::type_info const*>> const& containers) override
    {
      ++create_calls;
      for (auto const& [plcmnt, type] : containers) {
        created_containers.push_back(plcmnt.container_name());
      }
    }

    token register_write(product_identity const& product,
                         placement const& plcmnt,
                         void const* /*data*/,
                         std::type_info const& /*type*/) override
    {
      written_containers.push_back(plcmnt.container_name());
      written_products.push_back(product);
      return token{plcmnt.file_name(), plcmnt.container_name(), plcmnt.technology(), 0};
    }

    void commit_place(placement const& /*plcmnt*/, cell_index const& /*cell*/) override
    {
      ++commit_calls;
    }

    void finalize() override {}
  };

  // Minimal storage backend used to inspect the navigation tables without ROOT.
  class spy_storage_writer : public i_storage_writer {
  public:
    struct table {
      std::vector<std::string> columns;
      std::vector<std::vector<std::string>> rows;
    };

    std::map<std::string, std::vector<std::pair<std::string, std::string>>> descriptors;
    std::map<std::string, table> tables;
    std::vector<std::string> created_containers;
    std::vector<std::string> filled_containers;
    std::string throw_on_fill;

    void create_containers(
      std::vector<std::pair<placement, std::type_info const*>> const& containers,
      form::experimental::config::tech_setting_config const& /*settings*/) override
    {
      for (auto const& [plcmnt, type] : containers) {
        created_containers.push_back(plcmnt.container_name());
        auto const [top, column] = split(plcmnt.container_name());
        if (top.starts_with("nav_")) {
          tables[top].columns.push_back(column);
        }
      }
    }

    std::uint64_t fill_container(placement const& plcmnt,
                                 void const* data,
                                 std::type_info const& type) override
    {
      if (!throw_on_fill.empty() && plcmnt.container_name() == throw_on_fill) {
        throw std::runtime_error("spy_storage_writer: forced failure on " + throw_on_fill);
      }
      filled_containers.push_back(plcmnt.container_name());

      auto const [top, column] = split(plcmnt.container_name());
      if (top.starts_with("nav_")) {
        // Values are read at commit time.
        bound_[top].push_back(bound_value{.data = data, .type = &type});
      }
      // Each container has its own row counter.
      return rows_[plcmnt.container_name()]++;
    }

    void write_descriptor(std::string const& file_name,
                          std::vector<std::pair<std::string, std::string>> const& entries) override
    {
      descriptors[file_name] = entries;
    }

    void commit_containers(placement const& plcmnt) override
    {
      auto const [top, column] = split(plcmnt.container_name());
      auto const it = bound_.find(top);
      if (it == bound_.end()) {
        return;
      }
      std::vector<std::string> row;
      row.reserve(it->second.size());
      for (auto const& value : it->second) {
        row.push_back(*value.type == typeid(std::string)
                        ? *static_cast<std::string const*>(value.data)
                        : std::to_string(*static_cast<std::uint64_t const*>(value.data)));
      }
      tables[top].rows.push_back(std::move(row));
      it->second.clear();
    }

    /// Force the next row for a container.
    void set_next_row(std::string const& container_name, std::uint64_t row)
    {
      rows_[container_name] = row;
    }

  private:
    /// Value bound until commit.
    struct bound_value {
      void const* data;
      std::type_info const* type;
    };

    static std::pair<std::string, std::string> split(std::string const& container_name)
    {
      auto const slash = container_name.find('/');
      if (slash == std::string::npos) {
        return {container_name, std::string{}};
      }
      return {container_name.substr(0, slash), container_name.substr(slash + 1)};
    }

    std::map<std::string, std::uint64_t> rows_;
    std::map<std::string, std::vector<bound_value>> bound_;
  };

  std::string num(std::uint64_t value) { return std::to_string(value); }

  /// Single-layer data cell.
  cell_index event_cell(std::uint64_t event)
  {
    return cell_index{.id = "[event:" + std::to_string(event) + "]",
                      .hierarchy = {{"event"}},
                      .layer_values = {event}};
  }

  /// Two-layer data cell.
  cell_index event_segment_cell(std::uint64_t event, std::uint64_t segment)
  {
    return cell_index{.id = "[event:" + std::to_string(event) +
                            ", segment:" + std::to_string(segment) + "]",
                      .hierarchy = {{"event", "segment"}},
                      .layer_values = {event, segment}};
  }

  using form::test::test_stage;

  placement product_place(std::string const& creator,
                          std::string const& label,
                          form::technology::id tech = form::technology::id{},
                          std::string const& stage = test_stage)
  {
    return placement{
      "nav_test.root", build_full_label(build_row_space_name(tech, creator, stage), label), tech};
  }

  product_identity product_of(std::string const& creator,
                              std::string const& label,
                              std::string const& stage = test_stage)
  {
    return product_identity{.creator = creator, .stage = stage, .label = label};
  }
}

TEST_CASE("token default constructor", "[form]")
{
  token const t;
  CHECK(t.file_name().empty());
  CHECK(t.container_name().empty());
  CHECK(t.technology() == form::technology::id{});
  // Default-constructed token has no id set
  CHECK_FALSE(t.has_id());
}

TEST_CASE("token basics", "[form]")
{
  token const t("file.root", "container", form::technology::root_ttree, 42);
  CHECK(t.file_name() == "file.root");
  CHECK(t.container_name() == "container");
  CHECK(t.technology() == form::technology::root_ttree);
  CHECK(t.has_id());
  CHECK(t.id() == 42u);
}

TEST_CASE("technology::id configuration names", "[form]")
{
  using namespace form::technology;

  // Round-trip the implemented backends through from_string / to_string
  CHECK(from_string("ROOT_TTREE") == root_ttree);
  CHECK(from_string("ROOT_RNTUPLE") == root_rntuple);

  CHECK(to_string(root_ttree) == "ROOT_TTREE");
  CHECK(to_string(root_rntuple) == "ROOT_RNTUPLE");
  CHECK(to_string(hdf5) == "HDF5"); // reserved: still names itself for diagnostics

  // HDF5 is reserved but unimplemented: reject it at parse time rather than
  // silently falling back to a different storage.
  CHECK_THROWS_AS(from_string("HDF5"), std::runtime_error);

  // An unknown name throws; an unknown id stringifies to the sentinel
  CHECK_THROWS_AS(from_string("NOT_A_TECH"), std::runtime_error);
  CHECK(to_string(id{}) == "UNKNOWN");

  // An on-disk token is not a configuration name. The job configuration takes "ROOT_TTREE";
  // "root_ttree" is what a file carries, and naming the confusion beats "Unknown technology".
  CHECK_THROWS_AS(from_string("root_ttree"), std::runtime_error);
  CHECK_THROWS_WITH(from_string("root_ttree"),
                    Catch::Matchers::ContainsSubstring("on-disk token, not a configuration name"));
  CHECK_THROWS_AS(from_string("ROOT_Ttree"), std::runtime_error);
  CHECK_THROWS_AS(from_string(""), std::runtime_error);

  // Generic:  not selectable from a configuration
  CHECK_THROWS_AS(from_string("GENERIC"), std::runtime_error);
  CHECK_THROWS_AS(from_string("generic"), std::runtime_error);
}

TEST_CASE("technology::id on-disk tokens", "[form]")
{
  using namespace form::technology;

  static_assert(on_disk_token(root_ttree) == "root_ttree");
  static_assert(on_disk_token(root_rntuple) == "root_rntuple");
  static_assert(on_disk_token(id{}) == "generic");
  // hdf5 has no backend, but fixing its spelling now stops a future implementation from
  // picking a different one. Every registered token is pinned here.
  static_assert(on_disk_token(hdf5) == "hdf5");

  CHECK(on_disk_token(root_ttree) == "root_ttree");
  CHECK(on_disk_token(root_rntuple) == "root_rntuple");
  CHECK(on_disk_token(id{}) == "generic");

  for (auto const tech : {root_ttree, root_rntuple, id{}}) {
    CHECK(find_on_disk_token(on_disk_token(tech)) == std::optional{tech});
    CHECK(from_on_disk_token(on_disk_token(tech)) == tech);
  }

  static_assert(find_on_disk_token("ROOT_TTREE") == std::nullopt);
  CHECK(find_on_disk_token("ROOT_TTREE") == std::nullopt);
  CHECK(find_on_disk_token("Root_TTree") == std::nullopt);
  CHECK(find_on_disk_token("GENERIC") == std::nullopt);
  CHECK_THROWS_AS(from_on_disk_token("ROOT_TTREE"), std::runtime_error);

  CHECK(find_on_disk_token("not_a_token") == std::nullopt);
  CHECK(find_on_disk_token("") == std::nullopt);
  CHECK_THROWS_AS(from_on_disk_token("not_a_token"), std::runtime_error);
  CHECK_THROWS_AS(from_on_disk_token(""), std::runtime_error);

  CHECK(find_on_disk_token("hdf5") == std::optional{hdf5});
  CHECK_THROWS_AS(from_on_disk_token("hdf5"), std::runtime_error);

  CHECK_THROWS_AS(on_disk_token(id{.major = form::technology::major::root, .minor = 99}),
                  std::runtime_error);
}

TEST_CASE("layout descriptor: only this build's layout version is readable", "[form]")
{
  // Only the current layout version is supported.
  CHECK_NOTHROW(check_layout_version(form_layout_version, "f.root"));

  for (auto const* const other :
       {"", "0.0", "0.2", "0.9", "1.0", "1", "1.", ".1", "0.1.0", "x.1", " 0.1", "0.1 ", "-0.1"}) {
    CAPTURE(other);
    CHECK_THROWS_AS(check_layout_version(other, "f.root"), std::runtime_error);
  }
}

TEST_CASE("layout descriptor: technologies field and entry lookup", "[form]")
{
  using namespace form::technology;

  CHECK(parse_technologies("root_ttree", "f.root") == std::vector<id>{root_ttree});
  CHECK(parse_technologies("root_ttree,root_rntuple", "f.root") ==
        std::vector<id>{root_ttree, root_rntuple});
  CHECK(parse_technologies("generic", "f.root") == std::vector<id>{id{}});

  // Only valid on-disk technology tokens are accepted.
  for (auto const* const bad :
       {"", "ROOT_TTREE", "root_ttree,", ",root_ttree", "root_ttree,,root_rntuple", "nonsense"}) {
    CAPTURE(bad);
    CHECK_THROWS_AS(parse_technologies(bad, "f.root"), std::runtime_error);
  }

  std::vector<std::pair<std::string, std::string>> const entries{{"a", "1"}, {"b", "2"}};
  CHECK(descriptor_entry(entries, "a") == std::optional<std::string>{"1"});
  CHECK(descriptor_entry(entries, "b") == std::optional<std::string>{"2"});
  CHECK(descriptor_entry(entries, "missing") == std::nullopt);
}

TEST_CASE("technology::id members and ordering", "[form]")
{
  using namespace form::technology;

  // (major, minor) decomposition
  CHECK(root_ttree.major == major::root);
  CHECK(root_ttree.minor == 1);
  CHECK(root_rntuple.major == major::root);
  CHECK(root_rntuple.minor == 2);
  CHECK(hdf5.major == major::hdf5);
  CHECK(id{}.major == major::generic);

  // operator<=> compares BOTH parts: same major, different minor stay distinct
  CHECK(root_ttree != root_rntuple);
  CHECK(root_ttree < root_rntuple);
  CHECK(id{} == id{major::generic, 0});
}

TEST_CASE("storage_file basics", "[form]")
{
  storage_file f("test.root", 'o');
  CHECK(f.name() == "test.root");
  CHECK(f.mode() == 'o');
  CHECK_THROWS_AS(f.set_attribute("key", "value"), std::runtime_error);
}

TEST_CASE("storage_read_container basics", "[form]")
{
  storage_read_container c("my_container");
  CHECK(c.name() == "my_container");

  auto f = std::make_shared<storage_file>("test.root", 'o');
  c.set_file(f);

  void const* data = nullptr;
  CHECK_FALSE(c.read(1, &data, typeid(int)));
  c.prime(typeid(int));
  CHECK(c.entries() == 0);

  CHECK_THROWS_AS(c.set_attribute("key", "value"), std::runtime_error);

  SECTION("With slash")
  {
    storage_read_container c("parent/child");
    CHECK(c.top_name() == "parent");
    CHECK(c.col_name() == "child");
  }
  SECTION("Without slash")
  {
    storage_read_container c("no_slash");
    CHECK(c.top_name() == "no_slash");
    CHECK(c.col_name() == "Main");
  }
}

TEST_CASE("storage_write_container basics", "[form]")
{
  storage_write_container c("my_container");
  CHECK(c.name() == "my_container");

  auto f = std::make_shared<storage_file>("test.root", 'o');
  c.set_file(f);

  c.setup_write(typeid(int));
  int value = 0;
  c.fill(&value);
  c.commit();

  CHECK_THROWS_AS(c.set_attribute("key", "value"), std::runtime_error);
}

TEST_CASE("storage_write_association basics", "[form]")
{
  storage_write_association a("my_assoc/extra");
  CHECK(a.name() == "my_assoc"); // the association is named for the row space alone

  a.set_attribute("key",
                  "value"); // storage_write_association overrides set_attribute to do nothing
}

TEST_CASE("storage_associative_write_container basics", "[form]")
{
  SECTION("With slash")
  {
    storage_associative_write_container c("parent/child");
    CHECK(c.top_name() == "parent");
    CHECK(c.col_name() == "child");
  }
  SECTION("Without slash")
  {
    storage_associative_write_container c("no_slash");
    CHECK(c.top_name() == "no_slash");
    CHECK(c.col_name() == "Main");
  }

  storage_associative_write_container c("p/c");
  auto parent = std::make_shared<storage_write_container>("p");
  c.set_parent(parent);
}

TEST_CASE("Factories fallback", "[form]")
{
  auto f = create_file(form::technology::major::generic, "test.root", 'o');
  CHECK(dynamic_cast<storage_file*>(f.get()) != nullptr);

  auto rc = create_read_container(form::technology::id{}, "cont");
  CHECK(dynamic_cast<storage_read_container*>(rc.get()) != nullptr);

  auto wa = create_write_association(form::technology::id{}, "assoc");
  CHECK(dynamic_cast<storage_write_association*>(wa.get()) != nullptr);

  auto wc = create_write_container(form::technology::id{}, "cont");
  CHECK(dynamic_cast<storage_write_container*>(wc.get()) != nullptr);

  // HDF5 is reserved but unimplemented: every factory must fail loudly on the
  // hdf5 dispatch branch rather than silently return generic storage.
  CHECK_THROWS_AS(create_file(form::technology::major::hdf5, "test.h5", 'o'), std::runtime_error);
  CHECK_THROWS_AS(create_read_container(form::technology::hdf5, "cont"), std::runtime_error);
  CHECK_THROWS_AS(create_write_association(form::technology::hdf5, "assoc"), std::runtime_error);
  CHECK_THROWS_AS(create_write_container(form::technology::hdf5, "cont"), std::runtime_error);

  // A major FORM doesn't recognize at all must also fail loudly
  // major has a fixed underlying type, so an out-of-range value is legal at runtime
  auto const unknown_major =
    // NOLINTNEXTLINE(clang-analyzer-optin.core.EnumCastOutOfRange)
    form::technology::id{.major = static_cast<form::technology::major>(99), .minor = 0};
  CHECK_THROWS_AS(create_file(unknown_major.major, "test.dat", 'o'), std::runtime_error);
  CHECK_THROWS_AS(create_read_container(unknown_major, "cont"), std::runtime_error);
  CHECK_THROWS_AS(create_write_association(unknown_major, "assoc"), std::runtime_error);
  CHECK_THROWS_AS(create_write_container(unknown_major, "cont"), std::runtime_error);
}

TEST_CASE("Factories ROOT storage dispatch", "[form]")
{
#ifdef USE_ROOT_STORAGE
  auto rc_ttree = create_read_container(form::technology::root_ttree, "cont");
  CHECK(dynamic_cast<root_tbranch_read_container_imp*>(rc_ttree.get()) != nullptr);

  auto wa_ttree = create_write_association(form::technology::root_ttree, "assoc");
  CHECK(dynamic_cast<root_ttree_write_container_imp*>(wa_ttree.get()) != nullptr);

  auto wc_ttree = create_write_container(form::technology::root_ttree, "cont");
  CHECK(dynamic_cast<root_tbranch_write_container_imp*>(wc_ttree.get()) != nullptr);

  auto const unsupported_root =
    form::technology::id{.major = form::technology::major::root, .minor = 99};
  CHECK_THROWS_AS(create_read_container(unsupported_root, "cont"), std::runtime_error);
  CHECK_THROWS_AS(create_write_association(unsupported_root, "assoc"), std::runtime_error);
  CHECK_THROWS_AS(create_write_container(unsupported_root, "cont"), std::runtime_error);
#else
  CHECK_THROWS_AS(create_read_container(form::technology::root_ttree, "cont"), std::runtime_error);
  CHECK_THROWS_AS(create_write_association(form::technology::root_ttree, "assoc"),
                  std::runtime_error);
  CHECK_THROWS_AS(create_write_container(form::technology::root_ttree, "cont"), std::runtime_error);
#endif
}

TEST_CASE("Factories RNTuple storage dispatch", "[form]")
{
#ifdef USE_RNTUPLE_STORAGE
  auto rc_rntuple = create_read_container(form::technology::root_rntuple, "cont");
  CHECK(dynamic_cast<root_rfield_read_container_imp*>(rc_rntuple.get()) != nullptr);

  auto wa_rntuple = create_write_association(form::technology::root_rntuple, "assoc");
  CHECK(dynamic_cast<root_rntuple_write_container_imp*>(wa_rntuple.get()) != nullptr);

  auto wc_rntuple = create_write_container(form::technology::root_rntuple, "cont");
  CHECK(dynamic_cast<root_rfield_write_container_imp*>(wc_rntuple.get()) != nullptr);
#else
  CHECK_THROWS_AS(create_read_container(form::technology::root_rntuple, "cont"),
                  std::runtime_error);
  CHECK_THROWS_AS(create_write_association(form::technology::root_rntuple, "assoc"),
                  std::runtime_error);
  CHECK_THROWS_AS(create_write_container(form::technology::root_rntuple, "cont"),
                  std::runtime_error);
#endif
}

TEST_CASE("storage_reader basic operations", "[form]")
{
  auto storage = create_storage_reader();
  REQUIRE(storage != nullptr);

  form::experimental::config::tech_setting_config const settings;

  token const product_token("file.root", "cont", form::technology::id{}, 1);
  void const* read_data = nullptr;
  storage->read_container(product_token, &read_data, typeid(int), settings);

  CHECK_THROWS_AS(storage->get_index(product_token, "[event:1]", settings), std::runtime_error);
}

TEST_CASE("storage_reader read columns: a backend without rows yields empty columns", "[form]")
{
  auto reader = create_storage_reader();
  REQUIRE(reader != nullptr);
  form::experimental::config::tech_setting_config const settings;
  token const column{"file.root", "table/column", form::technology::id{}};

  CHECK(reader->read_uint64_column(column, settings).empty());
  CHECK(reader->read_string_column(column, settings).empty());
}

TEST_CASE("storage_writer basic operations", "[form]")
{
  auto storage = create_storage_writer();
  REQUIRE(storage != nullptr);

  form::experimental::config::tech_setting_config const settings;

  std::vector<std::pair<placement, std::type_info const*>> containers;
  containers.emplace_back(placement{"file.root", "cont", form::technology::id{}}, &typeid(int));

  storage->create_containers(containers, settings);

  placement const p2("file.root", "cont", form::technology::id{});
  int data = 42;
  storage->fill_container(p2, &data, typeid(int));
  storage->commit_containers(p2);
}

TEST_CASE("storage_writer: the descriptor reaches the file it names", "[form]")
{
  auto storage = create_storage_writer();
  form::experimental::config::tech_setting_config const settings;

  std::vector<std::pair<placement, std::type_info const*>> const containers{
    {placement{"file.root", "cont", form::technology::id{}}, &typeid(int)}};
  storage->create_containers(containers, settings);

  std::vector<std::pair<std::string, std::string>> const entries{
    {std::string{descriptor_layout_version_key}, std::string{form_layout_version}}};
  CHECK_NOTHROW(storage->write_descriptor("file.root", entries));

  // A file that was never created cannot be described; say so rather than drop the descriptor.
  CHECK_THROWS_AS(storage->write_descriptor("never_created.root", entries), std::runtime_error);
}

TEST_CASE("storage_file: the generic backend keeps the descriptor it is given", "[form]")
{
  storage_file file{"generic.dat", 'o'};
  CHECK_FALSE(file.read_descriptor().has_value());

  std::vector<std::pair<std::string, std::string>> const entries{
    {std::string{descriptor_layout_version_key}, std::string{form_layout_version}},
    {std::string{descriptor_technologies_key}, "generic"}};
  file.write_descriptor(entries);
  CHECK(file.read_descriptor() == entries);
}

TEST_CASE("storage_file: an empty descriptor is still a descriptor", "[form]")
{
  storage_file file{"generic_empty.dat", 'o'};
  file.write_descriptor({});
  CHECK(file.read_descriptor() == std::vector<std::pair<std::string, std::string>>{});
}

TEST_CASE("storage_file: a repeated descriptor key is rejected", "[form]")
{
  storage_file file{"generic_duplicate.dat", 'o'};
  std::vector<std::pair<std::string, std::string>> const repeated{
    {std::string{descriptor_technologies_key}, "generic"},
    {std::string{descriptor_technologies_key}, "root_ttree"}};

  CHECK_THROWS_WITH(file.write_descriptor(repeated),
                    Catch::Matchers::ContainsSubstring("appears more than once"));
  CHECK_FALSE(file.read_descriptor().has_value());
}

namespace {
  // Appends the row the writer would record for `key` in `tech`, for cells of `hierarchy`.
  void add_row(product_dictionary& dictionary,
               product_identity const& key,
               form::technology::id tech,
               cell_hierarchy const& hierarchy)
  {
    dictionary.product_name.push_back(key.label);
    dictionary.creator.push_back(key.creator);
    dictionary.stage.push_back(key.stage);
    dictionary.container_name.push_back(
      build_full_label(build_row_space_name(tech, key.creator, key.stage), key.label));
    dictionary.hierarchy_key.push_back(hierarchy_key(hierarchy));
    dictionary.navigation_container.push_back(navigation_table_name(hierarchy, tech));
    dictionary.navigation_column.push_back(navigation_row_column(key.creator, key.stage));
  }

  // A one-row-per-product dictionary for `tech`, all for cells of `hierarchy`.
  product_dictionary dictionary_of(std::vector<product_identity> const& keys,
                                   form::technology::id tech,
                                   cell_hierarchy const& hierarchy = cell_hierarchy{{"event"}})
  {
    product_dictionary dictionary;
    for (auto const& key : keys) {
      add_row(dictionary, key, tech, hierarchy);
    }
    return dictionary;
  }
}

TEST_CASE("navigation catalog: RNTuple is preferred when several technologies hold a product",
          "[form]")
{
  using form::technology::root_rntuple;
  using form::technology::root_ttree;
  using holders = std::vector<form::technology::id>;

  CHECK(choose_read_technology(holders{}) == std::nullopt);
  CHECK(choose_read_technology(holders{root_ttree}) == root_ttree);
  CHECK(choose_read_technology(holders{root_rntuple}) == root_rntuple);
  CHECK(choose_read_technology(holders{root_ttree, root_rntuple}) == root_rntuple);
  CHECK(choose_read_technology(holders{root_rntuple, root_ttree}) == root_rntuple);

  // A single holder is used whatever it is; a preference only decides between several.
  CHECK(choose_read_technology(holders{form::technology::id{}}) == form::technology::id{});
  // Several holders with no preference between them are refused rather than guessed.
  CHECK_THROWS_AS(choose_read_technology(holders{form::technology::id{}, form::technology::hdf5}),
                  std::runtime_error);
}

TEST_CASE("navigation catalog: products are located through their dictionaries", "[form]")
{
  using form::technology::root_rntuple;
  using form::technology::root_ttree;

  product_identity const hits{.creator = "tracker", .stage = "stage1", .label = "hits"};
  product_identity const later_hits{.creator = "tracker", .stage = "stage2", .label = "hits"};
  product_identity const showers{.creator = "shower", .stage = "stage1", .label = "showers"};

  cell_hierarchy const events{{"event"}};
  navigation_catalog catalog{"catalog.root"};
  catalog.add(root_ttree, dictionary_of({hits, showers}, root_ttree));
  catalog.add(root_rntuple, dictionary_of({hits, later_hits}, root_rntuple));

  // A location is exactly what its own dictionary recorded.
  REQUIRE(catalog.locations(showers).size() == 1);
  auto const& shower_location = catalog.select(showers, events);
  CHECK(shower_location.technology == root_ttree);
  CHECK(shower_location.container_name ==
        build_full_label(build_row_space_name(root_ttree, "shower", "stage1"), "showers"));
  CHECK(shower_location.navigation_column == navigation_row_column("shower", "stage1"));

  // The same product in both technologies: both locations are kept, and RNTuple is read.
  CHECK(catalog.locations(hits).size() == 2);
  CHECK(catalog.select(hits, events).technology == root_rntuple);

  // Stage is part of a product's identity, so stage2's hits are a different product.
  CHECK(catalog.locations(later_hits).size() == 1);
  CHECK(catalog.select(later_hits, events).technology == root_rntuple);

  // A product the file does not hold is reported by name.
  product_identity const missing{.creator = "tracker", .stage = "stage1", .label = "tracks"};
  CHECK(catalog.locations(missing).empty());
  CHECK_THROWS_WITH(catalog.select(missing, events),
                    Catch::Matchers::ContainsSubstring("holds no product 'tracks'"));
}

TEST_CASE("navigation catalog: a product's declared creator is recorded beside its writer",
          "[form]")
{
  using form::technology::root_ttree;

  // Two providers are written under their own names but declare one creator.
  product_identity const i{.creator = "source:provide_i", .stage = "stage1", .label = "i"};
  product_identity const j{.creator = "source:provide_j", .stage = "stage1", .label = "j"};
  product_identity const sum{.creator = "add:add", .stage = "stage1", .label = "sum"};
  product_identity const other_sum{.creator = "other:add", .stage = "stage1", .label = "sum"};
  using creators = std::vector<product_creators>;

  SECTION("as the dictionary states it")
  {
    auto dictionary = dictionary_of({i, j, sum, other_sum}, root_ttree);
    dictionary.declared_creator =
      std::vector<std::string>{"input", "input", "add:add", "other:add"};
    navigation_catalog catalog{"catalog.root"};
    catalog.add(root_ttree, dictionary);

    CHECK(catalog.creators("stage1", "i") ==
          creators{{.written = "source:provide_i", .declared = "input"}});
    CHECK(catalog.creators("stage1", "j") ==
          creators{{.written = "source:provide_j", .declared = "input"}});
    CHECK(catalog.creators("stage1", "sum") ==
          creators{{.written = "add:add", .declared = "add:add"},
                   {.written = "other:add", .declared = "other:add"}});
    CHECK(catalog.creators("stage2", "i").empty());
    CHECK(catalog.creators("stage1", "k").empty());
  }

  SECTION("as the creator it was written under, in a file without the column")
  {
    navigation_catalog catalog{"catalog.root"};
    catalog.add(root_ttree, dictionary_of({i, sum}, root_ttree));
    CHECK(catalog.creators("stage1", "i") ==
          creators{{.written = "source:provide_i", .declared = "source:provide_i"}});
  }

  SECTION("but not with a column of the wrong length")
  {
    auto dictionary = dictionary_of({i, j}, root_ttree);
    for (auto const& column : {std::vector<std::string>{}, std::vector<std::string>{"input"}}) {
      dictionary.declared_creator = column;
      navigation_catalog catalog{"catalog.root"};
      CHECK_THROWS_WITH(catalog.add(root_ttree, dictionary),
                        Catch::Matchers::ContainsSubstring("columns of different lengths"));
    }
  }
}

TEST_CASE("navigation catalog: a product is located per technology and hierarchy", "[form]")
{
  using Catch::Matchers::ContainsSubstring;
  using form::technology::root_rntuple;
  using form::technology::root_ttree;

  product_identity const hits{.creator = "tracker", .stage = "stage1", .label = "hits"};
  cell_hierarchy const events{{"event"}};
  cell_hierarchy const segments{{"event", "segment"}};
  cell_hierarchy const runs{{"run"}};

  // TTree holds hits for both hierarchies, RNTuple only for events.
  auto ttree = dictionary_of({hits}, root_ttree, events);
  add_row(ttree, hits, root_ttree, segments);

  navigation_catalog catalog{"hierarchies.root"};
  catalog.add(root_ttree, ttree);
  catalog.add(root_rntuple, dictionary_of({hits}, root_rntuple, events));

  CHECK(catalog.locations(hits).size() == 3);
  // The preference applies among the technologies holding the product for that hierarchy.
  CHECK(catalog.select(hits, events).technology == root_rntuple);
  CHECK(catalog.select(hits, segments).technology == root_ttree);
  CHECK(catalog.select(hits, segments).navigation_container ==
        navigation_table_name(segments, root_ttree));
  CHECK_THROWS_WITH(catalog.select(hits, runs), ContainsSubstring("for hierarchy 'run'"));
}

TEST_CASE("navigation catalog: the locations to read, one per hierarchy", "[form]")
{
  using Catch::Matchers::ContainsSubstring;
  using form::technology::root_rntuple;
  using form::technology::root_ttree;

  product_identity const hits{.creator = "tracker", .stage = "stage1", .label = "hits"};
  product_identity const tracks{.creator = "tracker", .stage = "stage1", .label = "tracks"};
  cell_hierarchy const events{{"event"}};
  cell_hierarchy const segments{{"event", "segment"}};

  auto ttree = dictionary_of({hits}, root_ttree, events);
  add_row(ttree, hits, root_ttree, segments);
  navigation_catalog catalog{"read_locations.root"};
  catalog.add(root_ttree, ttree);
  catalog.add(root_rntuple, dictionary_of({hits}, root_rntuple, events));

  // The same choice select() makes for each hierarchy: RNTuple for events, TTree for segments.
  auto const chosen = catalog.read_locations(hits);
  REQUIRE(chosen.size() == 2);
  for (auto const& hierarchy : {events, segments}) {
    CAPTURE(hierarchy_key(hierarchy));
    CHECK(std::ranges::count(chosen, catalog.select(hits, hierarchy)) == 1);
  }
  CHECK_THROWS_WITH(catalog.read_locations(tracks), ContainsSubstring("holds no product 'tracks'"));
}

TEST_CASE("navigation catalog: an unreadable dictionary is named when a product is not found",
          "[form]")
{
  using Catch::Matchers::ContainsSubstring;
  using form::technology::root_rntuple;
  using form::technology::root_ttree;

  product_identity const hits{.creator = "tracker", .stage = "stage1", .label = "hits"};
  product_identity const tracks{.creator = "tracker", .stage = "stage1", .label = "tracks"};
  cell_hierarchy const events{{"event"}};

  navigation_catalog catalog{"unreadable.root"};
  catalog.add(root_rntuple, dictionary_of({hits}, root_rntuple, events));
  catalog.add_unreadable(root_ttree, "no such container");

  // Products in the readable dictionary are located as usual.
  CHECK(catalog.select(hits, events).technology == root_rntuple);
  // A product not found may have been in the unreadable one, so the message says so.
  CHECK_THROWS_WITH(catalog.select(tracks, events),
                    ContainsSubstring("holds no product 'tracks'") &&
                      ContainsSubstring("'root_ttree', whose product dictionary could not be "
                                        "read: no such container"));
  CHECK_THROWS_WITH(catalog.read_locations(tracks), ContainsSubstring("no such container"));
  // If the preferred technology's dictionary is unreadable, a readable one is used.
  navigation_catalog fallback{"fallback.root"};
  fallback.add(root_ttree, dictionary_of({hits}, root_ttree, events));
  fallback.add_unreadable(root_rntuple, "no such container");
  CHECK(fallback.select(hits, events).technology == root_ttree);
  CHECK(fallback.read_locations(hits) == std::vector{fallback.select(hits, events)});

  // A technology is recorded once, whether read or not.
  CHECK_THROWS_WITH(catalog.add_unreadable(root_ttree, "again"), ContainsSubstring("added twice"));
  CHECK_THROWS_WITH(catalog.add(root_ttree, dictionary_of({}, root_ttree)),
                    ContainsSubstring("added twice"));
}

TEST_CASE("navigation catalog: a malformed dictionary is refused", "[form]")
{
  using Catch::Matchers::ContainsSubstring;
  using form::technology::root_ttree;
  product_identity const hits{.creator = "tracker", .stage = "stage1", .label = "hits"};
  navigation_catalog catalog{"malformed.root"};

  SECTION("columns of different lengths")
  {
    auto dictionary = dictionary_of({hits}, root_ttree);
    dictionary.navigation_column.clear();
    CHECK_THROWS_WITH(catalog.add(root_ttree, dictionary), ContainsSubstring("different lengths"));
  }
  SECTION("a product listed twice for the same hierarchy")
  {
    CHECK_THROWS_WITH(catalog.add(root_ttree, dictionary_of({hits, hits}, root_ttree)),
                      ContainsSubstring("more than once for hierarchy 'event'"));
  }
  SECTION("one technology's dictionary added twice")
  {
    catalog.add(root_ttree, dictionary_of({hits}, root_ttree));
    CHECK_THROWS_WITH(catalog.add(root_ttree, dictionary_of({}, root_ttree)),
                      ContainsSubstring("added twice"));
  }
}

TEST_CASE("persistence_reader basic operations", "[form]")
{
  auto p = create_persistence_reader();
  REQUIRE(p != nullptr);

  using namespace form::experimental::config;
  p->configure({"file.root"});

  tech_setting_config const tech_cfg;
  p->configure_tech_settings(tech_cfg);

  SECTION("Full Lifecycle")
  {
    void const* data = nullptr;
    CHECK_THROWS_AS(p->read("my_creator", test_stage, "prod", "[event:1]", &data, typeid(int)),
                    std::runtime_error);
  }
}

TEST_CASE("persistence_writer: register_write rejects a non-row-addressed backend", "[form]")
{
  using namespace form::experimental::config;

  auto p = create_persistence_writer();
  REQUIRE(p != nullptr);
  p->configure_tech_settings(tech_setting_config{});

  // The generic backend's write container is a no-op whose fill() returns invalid_row_id, so the
  // resulting token could never locate the product on read: register_write must reject it rather
  // than return an unusable token.
  placement const generic{"pw_basics_notset.generic", "my_creator/prod", form::technology::id{}};
  p->create_containers({{generic, &typeid(int)}});

  int val = 42;
  CHECK_THROWS_AS(p->register_write(product_of("my_creator", "prod"), generic, &val, typeid(int)),
                  std::runtime_error);
}

TEST_CASE("navigation rows: a stream's row is found by the cell's layer values", "[form]")
{
  // Two layers, four cells; the stream wrote nothing for cell (0, 1).
  navigation_rows const rows{
    "nav_test_cells_event_segment", {{0, 0, 0, 1}, {0, 1, 2, 0}}, {0, invalid_row_id, 1, 2}};
  using values = std::vector<std::uint64_t>;

  CHECK(rows.layer_count() == 2);
  CHECK(rows.cell_count() == 4);

  CHECK(rows.find(values{0, 0}) == cell_row{.presence = cell_presence::present, .row = 0});
  CHECK(rows.find(values{0, 2}) == cell_row{.presence = cell_presence::present, .row = 1});
  CHECK(rows.find(values{1, 0}) == cell_row{.presence = cell_presence::present, .row = 2});

  // The table has the cell, but this stream wrote nothing there: absent, with no row.
  CHECK(rows.find(values{0, 1}) == cell_row{.presence = cell_presence::absent});
  // The file has no such cell at all, which is a different answer.
  CHECK(rows.find(values{1, 1}) == cell_row{.presence = cell_presence::not_in_table});
}

TEST_CASE("navigation rows: the job cell has no layers", "[form]")
{
  navigation_rows const rows{"nav_test_cells_job", {}, {0}};
  CHECK(rows.layer_count() == 0);
  CHECK(rows.cell_count() == 1);
  CHECK(rows.find(std::vector<std::uint64_t>{}) ==
        cell_row{.presence = cell_presence::present, .row = 0});
}

TEST_CASE("navigation rows: a malformed table or lookup is refused", "[form]")
{
  using Catch::Matchers::ContainsSubstring;

  CHECK_THROWS_WITH((navigation_rows{"t", {{0, 1}, {0}}, {0, 1}}),
                    ContainsSubstring("different lengths"));
  CHECK_THROWS_WITH((navigation_rows{"t", {{0, 0}, {1, 1}}, {0, 1}}),
                    ContainsSubstring("lists cell (0, 1) more than once"));
  // The job table can hold only one cell, since every job cell has the same (empty) values.
  CHECK_THROWS_WITH((navigation_rows{"t", {}, {0, 1}}), ContainsSubstring("more than once"));

  navigation_rows const rows{"t", {{0}, {0}}, {0}};
  CHECK_THROWS_WITH(rows.find(std::vector<std::uint64_t>{0}),
                    ContainsSubstring("has 2 layers, but cell (0) has 1"));
}

TEST_CASE("form::experimental::config tests", "[form]")
{
  using namespace form::experimental::config;

  SECTION("item_config")
  {
    item_config cfg;
    cfg.add_item("prod1", "file1.root", form::technology::root_ttree);

    auto item = cfg.find_item("prod1");
    REQUIRE(item);
    // NOLINTNEXTLINE(bugprone-unchecked-optional-access) -- `REQUIRE` protects against incorrect access
    CHECK(item->product_name == "prod1");

    CHECK_FALSE(cfg.find_item("nonexistent").has_value());
  }

  SECTION("tech_setting_config")
  {
    tech_setting_config cfg;
    cfg.file_settings[form::technology::root_ttree]["file1.root"] = {{"attr", "val"}};
    cfg.container_settings[form::technology::root_ttree]["cont1"] = {{"cattr", "cval"}};

    auto ftable = cfg.get_file_table(form::technology::root_ttree, "file1.root");
    REQUIRE(ftable.size() == 1);
    CHECK(ftable[0].first == "attr");
    CHECK(ftable[0].second == "val");

    auto ctable = cfg.get_container_table(form::technology::root_ttree, "cont1");
    REQUIRE(ctable.size() == 1);
    CHECK(ctable[0].first == "cattr");
    CHECK(ctable[0].second == "cval");
  }
}

TEST_CASE("FORM source registry resolves exact type matches", "[form]")
{
  struct local_product {
    int value{};
  };

  form::experimental::register_form_vector_product_type<local_product>();

  auto const local_type = phlex::experimental::make_type_id<std::vector<local_product>>();
  CHECK(local_type.exact_type() == std::type_index{typeid(std::vector<local_product>)});
  auto const* entry = form::experimental::find_form_product_type(local_type.exact_type());
  REQUIRE(entry != nullptr);
  REQUIRE(entry->cpp_type != nullptr);
  CHECK(*entry->cpp_type == typeid(std::vector<local_product>));
}

TEST_CASE("FORM source registry keeps builtin mappings", "[form]")
{
  auto const bool_type = phlex::experimental::make_type_id<std::vector<bool>>();
  auto const* entry = form::experimental::find_form_product_type(bool_type.exact_type());

  REQUIRE(entry != nullptr);
  REQUIRE(entry->cpp_type != nullptr);
  CHECK(*entry->cpp_type == typeid(std::vector<bool>));
}

TEST_CASE("persistence_reader: throws when no input file is configured", "[form]")
{
  using namespace form::experimental::config;
  using Catch::Matchers::ContainsSubstring;

  auto reader = form::detail::experimental::create_persistence_reader();
  REQUIRE(reader != nullptr);
  reader->configure({});
  reader->configure_tech_settings(tech_setting_config{});

  void const* data = nullptr;
  CHECK_THROWS_WITH(reader->prime("creator", test_stage, "nonexistent", typeid(int)),
                    ContainsSubstring("no input files are configured"));
  CHECK_THROWS_WITH(reader->list_indices("creator", test_stage, "nonexistent"),
                    ContainsSubstring("no input files are configured"));
  CHECK_THROWS_WITH(
    reader->read("creator", test_stage, "nonexistent", "[event:1]", &data, typeid(int)),
    ContainsSubstring("no input files are configured"));
}

TEST_CASE("persistence_reader: rejects an input file listed more than once", "[form]")
{
  using Catch::Matchers::ContainsSubstring;

  auto reader = form::detail::experimental::create_persistence_reader();
  REQUIRE(reader != nullptr);
  CHECK_THROWS_WITH(reader->configure({"a.root", "a.root"}),
                    ContainsSubstring("input file 'a.root' is listed more than once"));
  CHECK_THROWS_WITH(reader->configure({"a.root", "b.root", "a.root"}),
                    ContainsSubstring("input file 'a.root' is listed more than once"));
  CHECK_NOTHROW(reader->configure({"a.root", "b.root"}));
}

TEST_CASE("form_reader_interface::indices exercises persistence list_indices path", "[form]")
{
  using namespace form::experimental::config;

  form::experimental::form_reader_interface reader{{"dummy_reader_test.root"},
                                                   tech_setting_config{}};

  // indices() calls persistence list_indices; with tech=0 the index container is
  // always empty, so it throws -- but the call itself covers form_reader.cpp L48.
  CHECK_THROWS_AS(reader.indices("creator", test_stage, "prod"), std::runtime_error);
}

TEST_CASE("form_reader_interface::read throws for a product it cannot locate", "[form]")
{
  using namespace form::experimental::config;

  form::experimental::form_reader_interface reader{{"dummy_reader_test.root"},
                                                   tech_setting_config{}};

  form::experimental::product_with_name product{
    .label = "missing", .data = nullptr, .type = &typeid(int)};
  CHECK_THROWS_AS(reader.read("creator", test_stage, "segment", product), std::runtime_error);
  CHECK_THROWS_AS(reader.read("creator", test_stage, event_cell(1), product), std::runtime_error);
}

TEST_CASE("cell conversion: a Phlex data cell becomes FORM's cell, outermost layer first", "[form]")
{
  using form::experimental::to_cell_index;

  // The job root is not a layer.
  auto const job = phlex::data_cell_index::job();
  auto const job_cell = to_cell_index(*job);
  CHECK(job_cell.is_job());
  CHECK(job_cell.consistent());
  CHECK(job_cell.id == job->to_string());

  auto const event = job->make_child("run", 3)->make_child("event", 7);
  auto const cell = to_cell_index(*event);
  CHECK(cell.hierarchy.layer_names == std::vector<std::string>{"run", "event"});
  CHECK(cell.layer_values == std::vector<std::uint64_t>{3, 7});
  CHECK(cell.consistent());
  CHECK(cell.id == event->to_string());
}

TEST_CASE("form_writer_interface handles missing product config without crashing", "[form]")
{
  using namespace form::experimental::config;

  item_config cfg;
  cfg.add_item("prod", "dummy_writer_test.root", form::technology::id{});
  form::experimental::form_writer_interface writer{cfg, tech_setting_config{}};

  form::experimental::product_with_name const product{
    .label = "missing", .data = nullptr, .type = &typeid(int)};
  CHECK_NOTHROW(writer.write("creator", test_stage, event_cell(1), product));
}

TEST_CASE("form_writer_interface creates containers once across events", "[form]")
{
  using namespace form::experimental::config;

  item_config cfg;
  cfg.add_item("prod", "form_writer_create_once.root", form::technology::root_ttree);

  auto spy = std::make_unique<spy_persistence_writer>();
  auto* spy_raw = spy.get();
  form::experimental::form_writer_interface writer{cfg, tech_setting_config{}, std::move(spy)};

  int payload = 7;
  form::experimental::product_with_name const product{
    .label = "prod", .data = &payload, .type = &typeid(int)};

  writer.write("creator", test_stage, event_cell(1), std::vector{product});
  writer.write("creator", test_stage, event_cell(2), std::vector{product});

  // Containers are created on the first event only; writes and commits still happen every event.
  CHECK(spy_raw->create_calls == 1);
  CHECK(spy_raw->written_containers.size() == 2);
  CHECK(spy_raw->commit_calls == 2);
}

TEST_CASE("form_writer_interface fans a product out to multiple destinations", "[form]")
{
  using namespace form::experimental::config;

  // The same product is configured for two destinations.
  item_config cfg;
  cfg.add_item("prod", "form_writer_fanout_a.root", form::technology::root_ttree);
  cfg.add_item("prod", "form_writer_fanout_b.root", form::technology::root_ttree);

  auto spy = std::make_unique<spy_persistence_writer>();
  auto* spy_raw = spy.get();
  form::experimental::form_writer_interface writer{cfg, tech_setting_config{}, std::move(spy)};

  int payload = 7;
  form::experimental::product_with_name const product{
    .label = "prod", .data = &payload, .type = &typeid(int)};

  writer.write("creator", test_stage, event_cell(1), std::vector{product});
  writer.write("creator", test_stage, event_cell(2), std::vector{product});

  // FORM names only the two product placements (the index is persistence's concern now), created
  // once on the first event.
  CHECK(spy_raw->create_calls == 1);
  CHECK(spy_raw->created_containers.size() == 2);
  // The product is filled into both destinations every event (2 places x 2 events)...
  CHECK(spy_raw->written_containers.size() == 4);
  // ...and each place is committed every event (2 places x 2 events): a place's row is only
  // written when that place is committed.
  CHECK(spy_raw->commit_calls == 4);
}

TEST_CASE("form_writer_interface skips unconfigured products in a vector write", "[form]")
{
  using namespace form::experimental::config;

  item_config cfg;
  cfg.add_item("prod", "form_writer_skip.root", form::technology::root_ttree);

  auto spy = std::make_unique<spy_persistence_writer>();
  auto* spy_raw = spy.get();
  form::experimental::form_writer_interface writer{cfg, tech_setting_config{}, std::move(spy)};

  int payload = 7;
  form::experimental::product_with_name const unconfigured{
    .label = "missing", .data = &payload, .type = &typeid(int)};

  CHECK_NOTHROW(writer.write("creator", test_stage, event_cell(1), std::vector{unconfigured}));

  // Nothing is configured for "missing": no container created, nothing written or committed.
  CHECK(spy_raw->create_calls == 0);
  CHECK(spy_raw->written_containers.empty());
  CHECK(spy_raw->commit_calls == 0);
}

TEST_CASE("form_writer_interface rejects a null injected persistence writer", "[form]")
{
  using namespace form::experimental::config;

  item_config cfg;
  cfg.add_item("prod", "form_writer_null_pers.root", form::technology::root_ttree);

  // The injecting constructor must fail loudly if handed a null persistence writer rather than
  // store it and crash on first use.
  CHECK_THROWS_AS((form::experimental::form_writer_interface{
                    cfg, tech_setting_config{}, std::unique_ptr<i_persistence_writer>{}}),
                  std::runtime_error);
}

TEST_CASE("form_writer_interface rejects a product first appearing at a sealed place", "[form]")
{
  using namespace form::experimental::config;

  // Two products share one destination (same file + technology), so they land in the same place.
  item_config cfg;
  cfg.add_item("early", "form_writer_seal.root", form::technology::root_ttree);
  cfg.add_item("late", "form_writer_seal.root", form::technology::root_ttree);

  auto spy = std::make_unique<spy_persistence_writer>();
  form::experimental::form_writer_interface writer{cfg, tech_setting_config{}, std::move(spy)};

  int payload = 7;
  form::experimental::product_with_name const early{
    .label = "early", .data = &payload, .type = &typeid(int)};
  form::experimental::product_with_name const late{
    .label = "late", .data = &payload, .type = &typeid(int)};

  // Record 1 writes "early", sealing the place's container structure.
  writer.write("creator", test_stage, event_cell(1), std::vector{early});
  // Record 2 introduces "late" at that already-sealed place: FORM rejects it rather than let the
  // backend crash adding a container after first write.
  CHECK_THROWS_AS(writer.write("creator", test_stage, event_cell(2), std::vector{late}),
                  std::runtime_error);
}

TEST_CASE("form_writer_interface commits only the places written this record", "[form]")
{
  using namespace form::experimental::config;

  // Two products go to two distinct destinations, so they occupy two separate places.
  item_config cfg;
  cfg.add_item("a", "form_writer_commit_a.root", form::technology::root_ttree);
  cfg.add_item("b", "form_writer_commit_b.root", form::technology::root_ttree);

  auto spy = std::make_unique<spy_persistence_writer>();
  auto* spy_raw = spy.get();
  form::experimental::form_writer_interface writer{cfg, tech_setting_config{}, std::move(spy)};

  int payload = 7;
  form::experimental::product_with_name const a{
    .label = "a", .data = &payload, .type = &typeid(int)};
  form::experimental::product_with_name const b{
    .label = "b", .data = &payload, .type = &typeid(int)};

  // Record 1 writes both products: both places are committed.
  writer.write("creator", test_stage, event_cell(1), std::vector{a, b});
  // Record 2 writes only "a": "b"'s place is known but received no data, so it is not committed.
  writer.write("creator", test_stage, event_cell(2), std::vector{a});

  // 2 commits on record 1 (a, b) + 1 commit on record 2 (a only) = 3.
  CHECK(spy_raw->commit_calls == 3);
}

namespace {
  class failing_finalize_writer : public spy_persistence_writer {
  public:
    bool throw_std_exception = true;

    void finalize() override
    {
      if (throw_std_exception) {
        throw std::runtime_error("finalize failed");
      }
      throw 42; // not derived from std::exception
    }
  };
}

TEST_CASE("form_writer_interface destruction survives a failing finalize", "[form]")
{
  using namespace form::experimental::config;

  item_config cfg;
  cfg.add_item("prod", "form_writer_finalize_fails.root", form::technology::root_ttree);

  SECTION("a std::exception is reported, not propagated")
  {
    auto spy = std::make_unique<failing_finalize_writer>();
    CHECK_NOTHROW([&] {
      form::experimental::form_writer_interface const writer{
        cfg, tech_setting_config{}, std::move(spy)};
    }());
  }

  SECTION("an unknown exception is reported, not propagated")
  {
    auto spy = std::make_unique<failing_finalize_writer>();
    spy->throw_std_exception = false;
    CHECK_NOTHROW([&] {
      form::experimental::form_writer_interface const writer{
        cfg, tech_setting_config{}, std::move(spy)};
    }());
  }
}

namespace {
  class counting_finalize_writer : public spy_persistence_writer {
  public:
    int finalize_calls = 0;

    void finalize() override { ++finalize_calls; }
  };
}

TEST_CASE("form_writer_interface is closed once finalized", "[form]")
{
  using namespace form::experimental::config;

  item_config cfg;
  cfg.add_item("prod", "form_writer_closed.root", form::technology::root_ttree);

  auto spy = std::make_unique<counting_finalize_writer>();
  auto* spy_raw = spy.get();
  form::experimental::form_writer_interface writer{cfg, tech_setting_config{}, std::move(spy)};

  int payload = 7;
  form::experimental::product_with_name const prod{
    .label = "prod", .data = &payload, .type = &typeid(int)};
  writer.write("creator", test_stage, event_cell(1), std::vector{prod});

  writer.finalize();
  REQUIRE(spy_raw->finalize_calls == 1);

  SECTION("finalizing again does nothing")
  {
    writer.finalize();
    CHECK(spy_raw->finalize_calls == 1);
  }

  SECTION("writing after finalize is rejected")
  {
    CHECK_THROWS_AS(writer.write("creator", test_stage, event_cell(2), std::vector{prod}),
                    std::runtime_error);
  }
}

TEST_CASE("form_source_type_registry product_from_data_fn throws on null data", "[form]")
{
  using namespace form::experimental;

  ensure_builtin_form_product_types_registered();
  auto const* entry = find_form_product_type(typeid(std::vector<int>));
  REQUIRE(entry != nullptr);
  REQUIRE(entry->product_from_data_fn != nullptr);

  CHECK_THROWS_AS(entry->product_from_data_fn(nullptr, "prod", "[]"), std::runtime_error);
}

TEST_CASE("FORM source registry: unregistered type returns nullptr", "[form]")
{
  struct never_registered {};
  auto const unknown_type = phlex::experimental::make_type_id<never_registered>();
  CHECK(form::experimental::find_form_product_type(unknown_type.exact_type()) == nullptr);
}

TEST_CASE("FORM source registry rejects coarse-only type matches", "[form]")
{
  std::type_index const registered_type{typeid(std::vector<int>)};
  // NOLINTNEXTLINE(modernize-avoid-c-arrays) -- testing a type that a user might try to register
  std::type_index const unregistered_type{typeid(int[3])};
  CHECK(form::experimental::find_form_product_type(registered_type) != nullptr);
  CHECK(form::experimental::find_form_product_type(unregistered_type) == nullptr);
}

TEST_CASE("FORM source registry: registration error paths", "[form]")
{
  SECTION("null conversion function throws")
  {
    CHECK_THROWS_AS(form::experimental::register_form_product_type(
                      typeid(double), form::experimental::form_source_product_from_data_fn{}),
                    std::runtime_error);
  }
}

// -------------------------------------------------------------------------------------------------
// Navigation layout: one navigation container per hierarchy per backend, plus a product dictionary.
// -------------------------------------------------------------------------------------------------

TEST_CASE("hierarchy keys and navigation column names", "[form]")
{
  SECTION("a hierarchy is its layer names, as the data cell carried them")
  {
    CHECK(hierarchy_key(cell_hierarchy{{"run", "subrun", "event"}}) == "run_subrun_event");
    CHECK(hierarchy_key(cell_hierarchy{{"event", "segment"}}) == "event_segment");
  }

  SECTION("a cell's hierarchy is its layer names, and only those")
  {
    cell_index const cell{
      .id = "[event:1, segment:2]", .hierarchy = {{"event", "segment"}}, .layer_values = {1, 2}};
    CHECK(cell.hierarchy == cell_hierarchy{{"event", "segment"}});

    cell_index const other{
      .id = "[event:7, segment:0]", .hierarchy = {{"event", "segment"}}, .layer_values = {7, 0}};
    CHECK(cell.hierarchy == other.hierarchy);
  }

  SECTION("hierarchies that flatten alike are still different hierarchies")
  {
    cell_hierarchy const split{{"a_b", "c"}};
    cell_hierarchy const joined{{"a", "b_c"}};
    CHECK(split != joined);
    CHECK(hierarchy_key(split) == hierarchy_key(joined));
  }

  SECTION("the job cell has no layers")
  {
    CHECK(hierarchy_key(cell_hierarchy{}) == "job");
    CHECK(cell_index{.id = "[]"}.is_job());
    CHECK(cell_index{.id = "[]"}.hierarchy == cell_hierarchy{});
  }

  SECTION("a layer the framework left unnamed still gets a usable column")
  {
    CHECK(unnamed_layer_name(0) == "layer0");
    CHECK(hierarchy_key(cell_hierarchy{{""}}) == "layer0");
    CHECK(hierarchy_key(cell_hierarchy{{"event", ""}}) == "event_layer1");
  }

  SECTION("an unnamed layer is not the layer that happens to be called 'layer0'")
  {
    cell_hierarchy const unnamed{{""}};
    cell_hierarchy const named{{"layer0"}};
    CHECK(unnamed != named);
    CHECK(hierarchy_key(unnamed) == hierarchy_key(named));
  }

  SECTION("names ROOT rejects are sanitized")
  {
    CHECK(sanitize_name("plugin:algorithm") == "plugin_algorithm");
    CHECK(sanitize_name("a.b") == "a_b");
    CHECK(navigation_row_column("plugin:algorithm", "stage1") == "plugin_algorithm__stage1_row");
    CHECK(hierarchy_key(cell_hierarchy{{"a.b", "c"}}) == "a_b_c");
  }

  SECTION("parallel layer vectors are what makes a cell usable")
  {
    CHECK(
      cell_index{.id = "[event:1]", .hierarchy = {{"event"}}, .layer_values = {1}}.consistent());
    CHECK_FALSE(cell_index{.id = "[event:1]", .hierarchy = {{"event"}}}.consistent());
  }

  SECTION("a navigation name carries the technology that wrote it")
  {
    CHECK(form::technology::on_disk_token(form::technology::root_ttree) == "root_ttree");
    CHECK(form::technology::on_disk_token(form::technology::root_rntuple) == "root_rntuple");
    CHECK(form::technology::on_disk_token(form::technology::id{}) == "generic");

    CHECK(navigation_table_name(cell_hierarchy{{"event"}}, form::technology::root_ttree) ==
          "nav_root_ttree_cells_event");
    CHECK(
      navigation_table_name(cell_hierarchy{{"event", "segment"}}, form::technology::root_rntuple) ==
      "nav_root_rntuple_cells_event_segment");
    CHECK(navigation_dictionary_name(form::technology::root_ttree) == "nav_root_ttree_products");

    // Navigation name use the reserved prefix.
    CHECK(navigation_table_name(cell_hierarchy{{"event"}}, form::technology::root_ttree)
            .starts_with(navigation_prefix));
    CHECK(navigation_dictionary_name(form::technology::id{}).starts_with(navigation_prefix));
  }
}

namespace {
  // Write one record of a (creator, stage) stream through persistence.
  void write_stage_record(form::detail::experimental::persistence_writer& writer,
                          std::string const& creator,
                          std::string const& stage,
                          std::vector<std::string> const& labels,
                          cell_index const& cell,
                          form::technology::id tech = form::technology::id{})
  {
    int payload = 0;
    std::vector<std::pair<placement, std::type_info const*>> containers;
    containers.reserve(labels.size());
    for (auto const& label : labels) {
      containers.emplace_back(product_place(creator, label, tech, stage), &typeid(int));
    }
    writer.create_containers(containers);

    for (auto const& label : labels) {
      writer.register_write(product_of(creator, label, stage),
                            product_place(creator, label, tech, stage),
                            &payload,
                            typeid(int));
    }
    writer.commit_place(product_place(creator, labels.front(), tech, stage), cell);
  }

  // Write one record at the test stage.
  void write_record(form::detail::experimental::persistence_writer& writer,
                    std::string const& creator,
                    std::vector<std::string> const& labels,
                    cell_index const& cell,
                    form::technology::id tech = form::technology::id{})
  {
    write_stage_record(writer, creator, test_stage, labels, cell, tech);
  }
}

TEST_CASE("navigation: one container per hierarchy, with that hierarchy's layer columns", "[form]")
{
  auto spy = std::make_unique<spy_storage_writer>();
  auto* store = spy.get();
  form::detail::experimental::persistence_writer writer{std::move(spy)};

  // Two hierarchies in one file.
  write_record(writer, "tracker", {"hits", "tracks"}, event_segment_cell(1, 0));
  write_record(writer, "tracker", {"hits", "tracks"}, event_segment_cell(1, 1));
  write_record(writer, "event_maker", {"summary"}, event_cell(1));
  writer.finalize();

  REQUIRE(store->tables.contains("nav_generic_cells_event_segment"));
  REQUIRE(store->tables.contains("nav_generic_cells_event"));

  // Each hierarchy carries its own layer columns, named as the data cell named them.
  auto const& segment_table = store->tables.at("nav_generic_cells_event_segment");
  CHECK(segment_table.columns ==
        std::vector<std::string>{"event", "segment", "tracker__test_stage_row"});
  CHECK(segment_table.rows.size() == 2);

  auto const& event_table = store->tables.at("nav_generic_cells_event");
  CHECK(event_table.columns == std::vector<std::string>{"event", "event_maker__test_stage_row"});
  CHECK(event_table.rows.size() == 1);
}

TEST_CASE("navigation: two technologies in one file each get their own containers", "[form]")
{
  auto spy = std::make_unique<spy_storage_writer>();
  auto* store = spy.get();
  form::detail::experimental::persistence_writer writer{std::move(spy)};

  write_record(writer, "tracker", {"hits"}, event_cell(1), form::technology::root_ttree);
  write_record(writer, "tracker", {"hits"}, event_cell(1), form::technology::root_rntuple);
  writer.finalize();

  CHECK(store->tables.contains("nav_root_ttree_cells_event"));
  CHECK(store->tables.contains("nav_root_rntuple_cells_event"));
  CHECK(store->tables.contains("nav_root_ttree_products"));
  CHECK(store->tables.contains("nav_root_rntuple_products"));

  CHECK(store->tables.at("nav_root_ttree_cells_event").rows.size() == 1);
  CHECK(store->tables.at("nav_root_rntuple_cells_event").rows.size() == 1);

  // The same (creator, stage) gets a separate row space per technology in the shared file.
  CHECK(std::ranges::count(store->filled_containers, "root_ttree__tracker__test_stage/hits") == 1);
  CHECK(std::ranges::count(store->filled_containers, "root_rntuple__tracker__test_stage/hits") ==
        1);
}

TEST_CASE("navigation: a data cell appears once, with one column per stream", "[form]")
{
  auto spy = std::make_unique<spy_storage_writer>();
  auto* store = spy.get();
  form::detail::experimental::persistence_writer writer{std::move(spy)};

  // Two creators over the same hierarchy: the wide table gains a column each, not a row each.
  write_record(writer, "tracker", {"hits"}, event_cell(1));
  write_record(writer, "shower", {"showers"}, event_cell(1));
  write_record(writer, "tracker", {"hits"}, event_cell(2));
  writer.finalize();

  auto const& table = store->tables.at("nav_generic_cells_event");
  CHECK(table.columns ==
        std::vector<std::string>{"event", "shower__test_stage_row", "tracker__test_stage_row"});
  REQUIRE(table.rows.size() == 2);

  // event 1: both creators wrote, each at its own container's row 0.
  CHECK(table.rows[0] == std::vector<std::string>{num(1), num(0), num(0)});
  // event 2: only the tracker wrote, so the shower column records absence.
  CHECK(table.rows[1] == std::vector<std::string>{num(2), num(invalid_row_id), num(1)});
}

TEST_CASE("navigation: the product dictionary resolves a product to its stream's column", "[form]")
{
  auto spy = std::make_unique<spy_storage_writer>();
  auto* store = spy.get();
  form::detail::experimental::persistence_writer writer{std::move(spy)};

  write_record(writer, "tracker", {"hits", "tracks"}, event_cell(1));
  write_record(writer, "tracker", {"hits", "tracks"}, event_cell(2));
  // The tracks are identified outside FORM by another creator than the one that wrote them.
  writer.record_declared_creator({.creator = "tracker", .stage = test_stage, .label = "tracks"},
                                 "reco");
  writer.finalize();

  auto const& dictionary = store->tables.at("nav_generic_products");
  // Technology is part of the dictionary identity, not a column.
  CHECK(dictionary.columns == std::vector<std::string>{"product_name",
                                                       "creator",
                                                       "stage",
                                                       "container_name",
                                                       "hierarchy_key",
                                                       "navigation_container",
                                                       "navigation_column",
                                                       "declared_creator",
                                                       "product_origin"});
  // One row per product, not per record.
  REQUIRE(dictionary.rows.size() == 2);

  auto const& hits = dictionary.rows[0];
  CHECK(hits[0] == "hits");
  CHECK(hits[1] == "tracker");
  CHECK(hits[2] == test_stage);
  CHECK(hits[3] == "generic__tracker__test_stage/hits");
  CHECK(hits[4] == "event");
  // The navigation container names the object that actually exists on disk.
  CHECK(hits[5] == "nav_generic_cells_event");
  CHECK(hits[6] == "tracker__test_stage_row");
  // Without a declared creator, a product is identified by the creator that wrote it.
  CHECK(hits[7] == "tracker");

  auto const& tracks = dictionary.rows[1];
  CHECK(tracks[0] == "tracks");
  CHECK(tracks[1] == "tracker");
  CHECK(tracks[7] == "reco");
}

TEST_CASE("navigation: a creator whose products disagree on their row is rejected", "[form]")
{
  auto spy = std::make_unique<spy_storage_writer>();
  auto* store = spy.get();
  form::detail::experimental::persistence_writer writer{std::move(spy)};

  int payload = 0;
  std::vector<std::pair<placement, std::type_info const*>> const containers{
    {product_place("tracker", "hits"), &typeid(int)},
    {product_place("tracker", "tracks"), &typeid(int)}};
  writer.create_containers(containers);

  // Force the two product containers to have different rows.
  store->set_next_row("generic__tracker__test_stage/tracks", 7);
  writer.register_write(
    product_of("tracker", "hits"), product_place("tracker", "hits"), &payload, typeid(int));
  writer.register_write(
    product_of("tracker", "tracks"), product_place("tracker", "tracks"), &payload, typeid(int));

  CHECK_THROWS_AS(writer.commit_place(product_place("tracker", "hits"), event_cell(1)),
                  std::runtime_error);

  CHECK(std::ranges::find(store->filled_containers, "generic__tracker__test_stage/index") ==
        store->filled_containers.end());
}

TEST_CASE("navigation: a failed product write abandons the whole record", "[form]")
{
  auto spy = std::make_unique<spy_storage_writer>();
  auto* store = spy.get();
  form::detail::experimental::persistence_writer writer{std::move(spy)};

  int payload = 0;
  std::vector<std::pair<placement, std::type_info const*>> const containers{
    {product_place("tracker", "hits"), &typeid(int)},
    {product_place("tracker", "tracks"), &typeid(int)}};
  writer.create_containers(containers);

  writer.register_write(
    product_of("tracker", "hits"), product_place("tracker", "hits"), &payload, typeid(int));

  // The backend fails on the record's second product.
  store->throw_on_fill = "generic__tracker__test_stage/tracks";
  CHECK_THROWS_AS(
    writer.register_write(
      product_of("tracker", "tracks"), product_place("tracker", "tracks"), &payload, typeid(int)),
    std::runtime_error);
  store->throw_on_fill.clear();

  // The first product's pending write was discarded because a partial record must not be navigable
  writer.commit_place(product_place("tracker", "hits"), event_cell(1));
  writer.finalize();
  CHECK_FALSE(store->tables.contains("nav_generic_cells_event"));
}

TEST_CASE("navigation: a stream writing one data cell twice is rejected", "[form]")
{
  auto spy = std::make_unique<spy_storage_writer>();
  form::detail::experimental::persistence_writer writer{std::move(spy)};

  // The wide table holds one row per stream per data cell, so the second write has nowhere to go.
  write_record(writer, "tracker", {"hits"}, event_cell(1));
  CHECK_THROWS_AS(write_record(writer, "tracker", {"hits"}, event_cell(1)), std::runtime_error);
}

TEST_CASE("navigation: a layer column colliding with a stream column is rejected", "[form]")
{
  auto spy = std::make_unique<spy_storage_writer>();
  form::detail::experimental::persistence_writer writer{std::move(spy)};

  // A layer named "tracker__test_stage_row" yields the same column name as the tracker's stream.
  cell_index const cell{.id = "[tracker__test_stage_row:1]",
                        .hierarchy = {{"tracker__test_stage_row"}},
                        .layer_values = {1}};

  // The record that introduces the clash is where it throws, so the job can still report it.
  CHECK_THROWS_AS(write_record(writer, "tracker", {"hits"}, cell), std::runtime_error);
}

TEST_CASE("navigation: the job cell is a hierarchy with no layer columns", "[form]")
{
  auto spy = std::make_unique<spy_storage_writer>();
  auto* store = spy.get();
  form::detail::experimental::persistence_writer writer{std::move(spy)};

  // The job cell has no layer columns.
  write_record(writer, "tracker", {"summary"}, cell_index{.id = "[]"});
  writer.finalize();

  auto const& table = store->tables.at("nav_generic_cells_job");
  CHECK(table.columns == std::vector<std::string>{"tracker__test_stage_row"});
  REQUIRE(table.rows.size() == 1);
  CHECK(table.rows[0] == std::vector<std::string>{num(0)});
}

TEST_CASE("navigation: two hierarchies claiming one container name are rejected", "[form]")
{
  auto second_record_throws = [](cell_index const& first, cell_index const& second) {
    auto spy = std::make_unique<spy_storage_writer>();
    auto* store = spy.get();
    form::detail::experimental::persistence_writer writer{std::move(spy)};

    write_record(writer, "tracker", {"hits"}, first);
    CHECK_THROWS_AS(write_record(writer, "tracker", {"hits"}, second), std::runtime_error);
    CHECK(store->tables.empty());
  };

  cell_index const job_cell{.id = "[]"};
  cell_index const named_job{.id = "[job:1]", .hierarchy = {{"job"}}, .layer_values = {1}};
  cell_index const joined{
    .id = "[event_segment:1]", .hierarchy = {{"event_segment"}}, .layer_values = {1}};

  SECTION("the job cell and a layer literally named job")
  {
    second_record_throws(job_cell, named_job);
  }

  SECTION("a layer literally named job and the job cell")
  {
    second_record_throws(named_job, job_cell);
  }

  SECTION("one layer name collides with two joined ones")
  {
    second_record_throws(joined, event_segment_cell(1, 0));
  }

  SECTION("two joined layer names collide with one")
  {
    second_record_throws(event_segment_cell(1, 0), joined);
  }
}

TEST_CASE("navigation: a cell whose layer vectors disagree is rejected", "[form]")
{
  auto spy = std::make_unique<spy_storage_writer>();
  form::detail::experimental::persistence_writer writer{std::move(spy)};

  // Layer names and values must line up; otherwise the row cannot be built.
  cell_index const broken{
    .id = "[event:1]", .hierarchy = {{"event", "segment"}}, .layer_values = {1}};
  CHECK_THROWS_AS(write_record(writer, "tracker", {"hits"}, broken), std::runtime_error);
}

TEST_CASE("navigation: the reserved container prefix is rejected", "[form]")
{
  auto spy = std::make_unique<spy_storage_writer>();
  form::detail::experimental::persistence_writer writer{std::move(spy)};

  // Reserve the "nav_" prefix for navigation containers.
  std::vector<std::pair<placement, std::type_info const*>> const containers{
    {placement{"nav_test.root", "nav_generic_cells_event/hits", form::technology::id{}},
     &typeid(int)}};
  CHECK_THROWS_AS(writer.create_containers(containers), std::runtime_error);
}

TEST_CASE("descriptor: names the layout version and the technologies present", "[form]")
{
  auto spy = std::make_unique<spy_storage_writer>();
  auto* store = spy.get();
  form::detail::experimental::persistence_writer writer{std::move(spy)};

  write_record(writer, "tracker", {"hits"}, event_cell(1));
  writer.finalize();

  using entries_t = std::vector<std::pair<std::string, std::string>>;
  CHECK(store->descriptors.at("nav_test.root") ==
        entries_t{{std::string{descriptor_layout_version_key}, std::string{form_layout_version}},
                  {std::string{descriptor_technologies_key}, "generic"}});
}

TEST_CASE("descriptor: one per file, listing every technology in it", "[form]")
{
  auto spy = std::make_unique<spy_storage_writer>();
  auto* store = spy.get();
  form::detail::experimental::persistence_writer writer{std::move(spy)};

  write_record(writer, "tracker", {"hits"}, event_cell(1), form::technology::root_ttree);
  write_record(writer, "shower", {"showers"}, event_cell(1), form::technology::root_rntuple);
  writer.finalize();

  REQUIRE(store->descriptors.size() == 1);
  CHECK(store->descriptors.at("nav_test.root").at(1) ==
        std::pair<std::string, std::string>{std::string{descriptor_technologies_key},
                                            "root_ttree,root_rntuple"});
}

TEST_CASE("descriptor: refuses a technology that products used but the plan never named", "[form]")
{
  auto spy = std::make_unique<spy_storage_writer>();
  form::detail::experimental::persistence_writer writer{std::move(spy)};

  int payload = 0;
  auto const place = product_place("tracker", "hits", form::technology::root_ttree);
  writer.register_write(product_of("tracker", "hits", test_stage), place, &payload, typeid(int));
  writer.commit_place(place, event_cell(1));

  CHECK_THROWS_AS(writer.finalize(), std::runtime_error);
}

TEST_CASE("descriptor: refuses a technology the plan never named for a file", "[form]")
{
  auto spy = std::make_unique<spy_storage_writer>();
  form::detail::experimental::persistence_writer writer{std::move(spy)};

  write_record(writer, "tracker", {"hits"}, event_cell(1), form::technology::root_ttree);

  int payload = 0;
  auto const unplanned = product_place("shower", "showers", form::technology::root_rntuple);
  writer.register_write(
    product_of("shower", "showers", test_stage), unplanned, &payload, typeid(int));
  writer.commit_place(unplanned, event_cell(2));

  CHECK_THROWS_AS(writer.finalize(), std::runtime_error);
}

TEST_CASE("descriptor: refuses a file that mixes major technologies", "[form]")
{
  auto spy = std::make_unique<spy_storage_writer>();
  form::detail::experimental::persistence_writer writer{std::move(spy)};

  write_record(writer, "tracker", {"hits"}, event_cell(1), form::technology::root_ttree);
  write_record(writer, "shower", {"showers"}, event_cell(1), form::technology::hdf5);
  CHECK_THROWS_AS(writer.finalize(), std::runtime_error);
}

TEST_CASE("descriptor: its name is reserved against product row spaces", "[form]")
{
  auto spy = std::make_unique<spy_storage_writer>();
  form::detail::experimental::persistence_writer writer{std::move(spy)};

  std::vector<std::pair<placement, std::type_info const*>> const containers{
    {placement{"d.root", std::string{descriptor_object_name} + "/hits", form::technology::id{}},
     &typeid(int)}};
  CHECK_THROWS_AS(writer.create_containers(containers), std::runtime_error);
}

TEST_CASE("descriptor: a rejected batch leaves no plan behind", "[form]")
{
  auto spy = std::make_unique<spy_storage_writer>();
  auto* store = spy.get();
  form::detail::experimental::persistence_writer writer{std::move(spy)};

  std::vector<std::pair<placement, std::type_info const*>> const batch{
    {placement{"rejected.root", "tracker/hits", form::technology::id{}}, &typeid(int)},
    {placement{"rejected.root", std::string{navigation_prefix} + "_x/hits", form::technology::id{}},
     &typeid(int)}};
  CHECK_THROWS_AS(writer.create_containers(batch), std::runtime_error);

  CHECK(store->created_containers.empty());

  CHECK_NOTHROW(writer.finalize());
  CHECK(store->descriptors.empty());
}

TEST_CASE("navigation: finalize is idempotent", "[form]")
{
  auto spy = std::make_unique<spy_storage_writer>();
  auto* store = spy.get();
  form::detail::experimental::persistence_writer writer{std::move(spy)};

  write_record(writer, "tracker", {"hits"}, event_cell(1));
  writer.finalize();
  writer.finalize();

  // Written once, not twice.
  CHECK(store->tables.at("nav_generic_cells_event").rows.size() == 1);
  CHECK(store->tables.at("nav_generic_cells_event").columns ==
        std::vector<std::string>{"event", "tracker__test_stage_row"});
}

TEST_CASE("navigation: each row space still has its index", "[form]")
{
  // Keep the existing index for the current read path; it lives in the (creator, stage) row space.
  auto spy = std::make_unique<spy_storage_writer>();
  auto* store = spy.get();
  form::detail::experimental::persistence_writer writer{std::move(spy)};

  write_record(writer, "tracker", {"hits"}, event_cell(1));
  writer.finalize();

  CHECK(std::ranges::find(store->filled_containers, "generic__tracker__test_stage/index") !=
        store->filled_containers.end());
}

// -------------------------------------------------------------------------------------------------
// Stages: the same creator may write at more than one stage. Each (creator, stage) is its own
// stream, with its own physical row space ("technology__creator__stage"), index, and navigation
// column.
// -------------------------------------------------------------------------------------------------

namespace {
  struct staged_writer {
    spy_storage_writer* store;
    std::unique_ptr<form::experimental::form_writer_interface> form;
  };

  staged_writer make_staged_writer(std::vector<std::string> const& labels)
  {
    using namespace form::experimental::config;
    item_config cfg;
    for (auto const& label : labels) {
      cfg.add_item(label, "stage_test.root", form::technology::id{});
    }
    auto spy = std::make_unique<spy_storage_writer>();
    auto* store = spy.get();
    return staged_writer{
      .store = store,
      .form = std::make_unique<form::experimental::form_writer_interface>(
        cfg,
        tech_setting_config{},
        std::make_unique<form::detail::experimental::persistence_writer>(std::move(spy)))};
  }

  std::vector<form::experimental::product_with_name> products_of(
    std::vector<std::string> const& labels, int const& payload)
  {
    std::vector<form::experimental::product_with_name> products;
    products.reserve(labels.size());
    for (auto const& label : labels) {
      products.push_back({.label = label, .data = &payload, .type = &typeid(int)});
    }
    return products;
  }

  bool was_filled(spy_storage_writer const& store, std::string const& container)
  {
    return std::ranges::find(store.filled_containers, container) != store.filled_containers.end();
  }

  spy_storage_writer const& write_two_stages(staged_writer& writer)
  {
    int const payload = 0;
    auto& form = *writer.form;
    form.write("tracker", "stage1", event_cell(1), products_of({"hits", "tracks"}, payload));
    form.write("tracker", "stage2", event_cell(1), products_of({"hits", "vertices"}, payload));
    form.write("tracker", "stage1", event_cell(2), products_of({"hits", "tracks"}, payload));
    form.write("tracker", "stage2", event_cell(3), products_of({"hits", "vertices"}, payload));
    form.finalize();
    return *writer.store;
  }
}

TEST_CASE("stage: (technology, creator, stage) maps to row space and column", "[form]")
{
  using form::technology::root_rntuple;
  using form::technology::root_ttree;

  // Logical (technology, creator, stage) -> physical row space -> navigation column.
  CHECK(build_row_space_name(root_ttree, "tracker", "stage1") == "root_ttree__tracker__stage1");
  CHECK(build_stream_name("tracker", "stage1") == "tracker__stage1");
  // The column name drops the technology, which the navigation table name already carries.
  CHECK(navigation_row_column("tracker", "stage1") == "tracker__stage1_row");
  CHECK(build_row_space_name(form::technology::id{}, "tracker", "stage1") ==
        "generic__tracker__stage1");
  CHECK(build_row_space_name(root_ttree, "tracker", "stage1") !=
        build_row_space_name(root_ttree, "tracker", "stage2"));

  // The same (creator, stage) in two technologies gets two row spaces, so they can share a file.
  CHECK(build_row_space_name(root_rntuple, "tracker", "stage1") == "root_rntuple__tracker__stage1");
  CHECK(build_row_space_name(root_ttree, "tracker", "stage1") !=
        build_row_space_name(root_rntuple, "tracker", "stage1"));

  // The row space keeps the creator as written; only the column name is sanitized.
  CHECK(build_row_space_name(root_ttree, "plugin:algorithm", "stage1") ==
        "root_ttree__plugin:algorithm__stage1");
  CHECK(navigation_row_column("plugin:algorithm", "stage1") == "plugin_algorithm__stage1_row");

  // An empty stage is an ordinary value: no special case and no pre-stage "creator" layout.
  CHECK(build_row_space_name(root_ttree, "tracker", "") == "root_ttree__tracker__");
  CHECK(navigation_row_column("tracker", "") == "tracker___row");

  // Storage splits a container name at its first '/'.
  CHECK_THROWS_AS(build_row_space_name(root_ttree, "tracker", "stage/1"), std::runtime_error);
  CHECK_THROWS_AS(build_row_space_name(root_ttree, "plugin/tracker", "stage1"), std::runtime_error);
}

TEST_CASE("stage: FORM passes the product's creator and stage to persistence explicitly", "[form]")
{
  using namespace form::experimental::config;

  item_config cfg;
  cfg.add_item("hits", "stage_identity.root", form::technology::root_ttree);

  auto spy = std::make_unique<spy_persistence_writer>();
  auto* spy_raw = spy.get();
  form::experimental::form_writer_interface writer{cfg, tech_setting_config{}, std::move(spy)};

  int payload = 7;
  form::experimental::product_with_name const hits{
    .label = "hits", .data = &payload, .type = &typeid(int)};
  writer.write("tracker", "stage1", event_cell(1), hits);
  writer.write("tracker", "stage2", event_cell(1), hits);

  CHECK(spy_raw->written_products == std::vector{product_of("tracker", "hits", "stage1"),
                                                 product_of("tracker", "hits", "stage2")});
  CHECK(spy_raw->written_containers ==
        std::vector<std::string>{"root_ttree__tracker__stage1/hits",
                                 "root_ttree__tracker__stage2/hits"});
  // Each (creator, stage) gets its own containers.
  CHECK(spy_raw->created_containers ==
        std::vector<std::string>{"root_ttree__tracker__stage1/hits",
                                 "root_ttree__tracker__stage2/hits"});
}

TEST_CASE("stage: FORM rejects a stage that cannot name a row space", "[form]")
{
  auto writer = make_staged_writer({"hits"});
  int const payload = 0;
  CHECK_THROWS_AS(
    writer.form->write("tracker", "stage/1", event_cell(1), products_of({"hits"}, payload)),
    std::runtime_error);
  CHECK(writer.store->filled_containers.empty());
}

TEST_CASE("stage: one creator at two stages writes two independent row spaces", "[form]")
{
  auto writer = make_staged_writer({"hits", "tracks", "vertices"});
  auto const& store = write_two_stages(writer);

  // Stage stage1 products, and that row space's own index.
  CHECK(was_filled(store, "generic__tracker__stage1/hits"));
  CHECK(was_filled(store, "generic__tracker__stage1/tracks"));
  CHECK(was_filled(store, "generic__tracker__stage1/index"));
  // Stage stage2 products, with a different product set, and its own index.
  CHECK(was_filled(store, "generic__tracker__stage2/hits"));
  CHECK(was_filled(store, "generic__tracker__stage2/vertices"));
  CHECK(was_filled(store, "generic__tracker__stage2/index"));

  // Nothing is written to a creator-only row space, and neither stage writes the other's products.
  CHECK_FALSE(was_filled(store, "tracker/hits"));
  CHECK_FALSE(was_filled(store, "tracker/index"));
  CHECK_FALSE(was_filled(store, "generic__tracker__stage2/tracks"));
  CHECK_FALSE(was_filled(store, "generic__tracker__stage1/vertices"));

  // Each row space counts its own rows: two records each, so rows 0 and 1 in both.
  auto const fills = [&store](std::string const& container) {
    return std::ranges::count(store.filled_containers, container);
  };
  CHECK(fills("generic__tracker__stage1/hits") == 2);
  CHECK(fills("generic__tracker__stage1/index") == 2);
  CHECK(fills("generic__tracker__stage2/hits") == 2);
  CHECK(fills("generic__tracker__stage2/index") == 2);
}

TEST_CASE("stage: one creator at two stages has two navigation columns", "[form]")
{
  auto writer = make_staged_writer({"hits", "tracks", "vertices"});
  auto const& store = write_two_stages(writer);

  // One table for the hierarchy -- not one per stage -- with one column per (creator, stage).
  REQUIRE(store.tables.contains("nav_generic_cells_event"));
  CHECK(std::ranges::count_if(store.tables, [](auto const& table) {
          return table.first.starts_with("nav_generic_cells_");
        }) == 1);
  auto const& table = store.tables.at("nav_generic_cells_event");
  CHECK(table.columns ==
        std::vector<std::string>{"event", "tracker__stage1_row", "tracker__stage2_row"});

  // One row per data cell; event 1 holds the creator at both stages, each in its own row space.
  REQUIRE(table.rows.size() == 3);
  CHECK(table.rows[0] == std::vector<std::string>{num(1), num(0), num(0)});
  CHECK(table.rows[1] == std::vector<std::string>{num(2), num(1), num(invalid_row_id)});
  CHECK(table.rows[2] == std::vector<std::string>{num(3), num(invalid_row_id), num(1)});
}

TEST_CASE("stage: the product dictionary records each product's stage", "[form]")
{
  auto writer = make_staged_writer({"hits", "tracks", "vertices"});
  auto const& store = write_two_stages(writer);

  auto const& dictionary = store.tables.at("nav_generic_products");
  REQUIRE(dictionary.columns == std::vector<std::string>{"product_name",
                                                         "creator",
                                                         "stage",
                                                         "container_name",
                                                         "hierarchy_key",
                                                         "navigation_container",
                                                         "navigation_column",
                                                         "declared_creator",
                                                         "product_origin"});

  // (product, creator, stage, hierarchy) is the logical identity: "hits" appears once per stage,
  // and each product appears once however many cells it was written for.
  using row = std::vector<std::string>;
  CHECK(dictionary.rows == std::vector<row>{
                             row{"hits",
                                 "tracker",
                                 "stage1",
                                 "generic__tracker__stage1/hits",
                                 "event",
                                 "nav_generic_cells_event",
                                 "tracker__stage1_row",
                                 "tracker",
                                 ""},
                             row{"tracks",
                                 "tracker",
                                 "stage1",
                                 "generic__tracker__stage1/tracks",
                                 "event",
                                 "nav_generic_cells_event",
                                 "tracker__stage1_row",
                                 "tracker",
                                 ""},
                             row{"hits",
                                 "tracker",
                                 "stage2",
                                 "generic__tracker__stage2/hits",
                                 "event",
                                 "nav_generic_cells_event",
                                 "tracker__stage2_row",
                                 "tracker",
                                 ""},
                             row{"vertices",
                                 "tracker",
                                 "stage2",
                                 "generic__tracker__stage2/vertices",
                                 "event",
                                 "nav_generic_cells_event",
                                 "tracker__stage2_row",
                                 "tracker",
                                 ""},
                           });
}

TEST_CASE("stage: two (creator, stage) pairs naming one row space are rejected", "[form]")
{
  auto spy = std::make_unique<spy_storage_writer>();
  auto* store = spy.get();
  form::detail::experimental::persistence_writer writer{std::move(spy)};

  // Single underscores in names do not collide: "generic__a_b__c" and "generic__a__b_c".
  write_stage_record(writer, "a_b", "c", {"hits"}, event_cell(1));
  CHECK_NOTHROW(write_stage_record(writer, "a", "b_c", {"hits"}, event_cell(1)));

  // "x_" at "y" and "x" at "_y" both join to the row space "generic__x___y".
  write_stage_record(writer, "x_", "y", {"hits"}, event_cell(1));
  CHECK_THROWS_AS(write_stage_record(writer, "x", "_y", {"hits"}, event_cell(2)),
                  std::runtime_error);

  // The clash is caught before the second stream fills a row of the first stream's row space.
  CHECK(std::ranges::count(store->filled_containers, "generic__x___y/hits") == 1);

  // An empty stage takes part like any other: "t_" at "" and "t" at "_" both join to
  // "generic__t___".
  write_stage_record(writer, "t_", "", {"hits"}, event_cell(1));
  CHECK_THROWS_AS(write_stage_record(writer, "t", "_", {"hits"}, event_cell(2)),
                  std::runtime_error);
  CHECK(std::ranges::count(store->filled_containers, "generic__t___/hits") == 1);
}

TEST_CASE("stage: two streams naming one navigation column are rejected", "[form]")
{
  auto spy = std::make_unique<spy_storage_writer>();
  form::detail::experimental::persistence_writer writer{std::move(spy)};

  // Different row spaces ("generic__a:b__c" and "generic__a_b__c"), but both sanitize to the
  // column "a_b__c_row".
  write_stage_record(writer, "a:b", "c", {"hits"}, event_cell(1));
  CHECK_THROWS_AS(write_stage_record(writer, "a_b", "c", {"hits"}, event_cell(2)),
                  std::runtime_error);
}

TEST_CASE("stage: a product written twice for one data cell is rejected", "[form]")
{
  auto spy = std::make_unique<spy_storage_writer>();
  form::detail::experimental::persistence_writer writer{std::move(spy)};

  CHECK_THROWS_AS(write_stage_record(writer, "tracker", "stage1", {"hits", "hits"}, event_cell(1)),
                  std::runtime_error);

  write_stage_record(writer, "tracker", "stage1", {"hits"}, event_cell(2));
  CHECK_THROWS_AS(write_stage_record(writer, "tracker", "stage1", {"hits"}, event_cell(2)),
                  std::runtime_error);

  CHECK_NOTHROW(write_stage_record(writer, "tracker", "stage2", {"hits"}, event_cell(2)));
}

TEST_CASE("stage: FORM rejects a record carrying one product twice before writing it", "[form]")
{
  auto writer = make_staged_writer({"hits"});
  int const payload = 0;
  CHECK_THROWS_AS(
    writer.form->write("tracker", "stage1", event_cell(1), products_of({"hits", "hits"}, payload)),
    std::runtime_error);
  CHECK(writer.store->filled_containers.empty());
}

TEST_CASE("stage: an empty stage is written like any other stage", "[form]")
{
  auto writer = make_staged_writer({"hits"});
  int const payload = 0;
  writer.form->write("tracker", "", event_cell(1), products_of({"hits"}, payload));
  writer.form->write("tracker", test_stage, event_cell(1), products_of({"hits"}, payload));
  writer.form->finalize();
  auto const& store = *writer.store;

  CHECK(was_filled(store, "generic__tracker__/hits"));
  CHECK(was_filled(store, "generic__tracker__/index"));
  CHECK_FALSE(was_filled(store, "tracker/hits"));
  CHECK_FALSE(was_filled(store, "tracker/index"));

  CHECK(store.tables.at("nav_generic_cells_event").columns ==
        std::vector<std::string>{"event", "tracker___row", "tracker__test_stage_row"});

  auto const& dictionary = store.tables.at("nav_generic_products");
  REQUIRE(dictionary.rows.size() == 2);
  CHECK(dictionary.rows[0] == std::vector<std::string>{"hits",
                                                       "tracker",
                                                       "",
                                                       "generic__tracker__/hits",
                                                       "event",
                                                       "nav_generic_cells_event",
                                                       "tracker___row",
                                                       "tracker",
                                                       ""});
}

TEST_CASE("stage: different creators at different stages each get their own stream", "[form]")
{
  // False positive: staged_writer::form retains unique_ptr ownership; leak-sanitizer test passes.
  // NOLINTNEXTLINE(clang-analyzer-cplusplus.NewDeleteLeaks)
  auto writer = make_staged_writer({"hits", "showers"});
  int const payload = 0;
  auto& form = *writer.form;
  form.write("tracker", "stage1", event_cell(1), products_of({"hits"}, payload));
  form.write("shower", "stage1", event_cell(1), products_of({"showers"}, payload));
  form.write("tracker", "stage2", event_cell(1), products_of({"hits"}, payload));
  form.write("shower", "stage2", event_cell(2), products_of({"showers"}, payload));
  form.finalize();
  auto const& store = *writer.store;

  for (auto const* container : {"generic__tracker__stage1/index",
                                "generic__shower__stage1/index",
                                "generic__tracker__stage2/index",
                                "generic__shower__stage2/index"}) {
    CHECK(was_filled(store, container));
  }

  auto const& table = store.tables.at("nav_generic_cells_event");
  CHECK(table.columns == std::vector<std::string>{"event",
                                                  "shower__stage1_row",
                                                  "shower__stage2_row",
                                                  "tracker__stage1_row",
                                                  "tracker__stage2_row"});
  REQUIRE(table.rows.size() == 2);
  CHECK(table.rows[0] ==
        std::vector<std::string>{num(1), num(0), num(invalid_row_id), num(0), num(0)});
  CHECK(table.rows[1] ==
        std::vector<std::string>{
          num(2), num(invalid_row_id), num(0), num(invalid_row_id), num(invalid_row_id)});
}
