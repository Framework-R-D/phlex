//Tests for FORM's storage layer's design requirements

#include "core/cell_index.hpp"
#include "core/container_naming.hpp"
#include "core/placement.hpp"
#include "core/product_identity.hpp"
#include "core/technology.hpp"
#include "core/token.hpp"
#include "form/config.hpp"
#include "persistence/ipersistence_reader.hpp"
#include "persistence/ipersistence_writer.hpp"
#include "persistence/navigation_catalog.hpp"
#include "persistence/navigation_naming.hpp"
#include "persistence/navigation_rows.hpp"
#include "root_storage/root_descriptor.hpp"
#include "root_storage/root_tfile.hpp"
#include "root_storage/root_ttree_write_container.hpp"
#include "storage/descriptor.hpp"
#include "storage/factories.hpp"
#include "storage/istorage.hpp"
#include "storage/storage_associative_write_container.hpp"
#include "storage/storage_file.hpp"
#include "storage/storage_reader.hpp"
#include "storage/storage_write_container.hpp"
#include "test/form/navigation_check.hpp"
#include "test/form/test_helpers.hpp"
#include "test/form/test_utils.hpp"

#include <TBranch.h>
#include <TClass.h>
#include <TFile.h>
#include <TKey.h>
#include <TNamed.h>
#include <TTree.h>
#include <catch2/catch_message.hpp>
#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <latch>
#include <memory>
#include <numbers>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <typeinfo>
#include <utility>
#include <vector>

using namespace form::detail::experimental;

namespace {
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables)
  form::technology::id technology = form::technology::root_ttree; //Potentially overridden in main
  //Non-const global variable required by limitations of Catch2

  using form::test::test_stage;

  std::string row_space(std::string const& creator,
                        std::string const& stage = test_stage,
                        form::technology::id tech = technology)
  {
    return build_row_space_name(tech, creator, stage);
  }

  // FORM now resolves placements and hands them to the persistence executor; these tests build the
  // same (file, row-space/label, technology) placements that FORM resolves.
  placement make_placement(std::string const& file_name,
                           std::string const& creator,
                           std::string const& label,
                           form::technology::id tech,
                           std::string const& stage = test_stage)
  {
    return placement{file_name, build_full_label(row_space(creator, stage, tech), label), tech};
  }

  product_identity identity(std::string const& creator,
                            std::string const& label,
                            std::string const& stage = test_stage)
  {
    return product_identity{.creator = creator, .stage = stage, .label = label};
  }

  cell_index make_cell(std::uint64_t event, std::uint64_t segment)
  {
    return cell_index{.id = "[event:" + std::to_string(event) +
                            ", segment:" + std::to_string(segment) + "]",
                      .hierarchy = {{"event", "segment"}},
                      .layer_values = {event, segment}};
  }

  cell_index event_cell(std::uint64_t event)
  {
    return cell_index{.id = "[event:" + std::to_string(event) + "]",
                      .hierarchy = {{"event"}},
                      .layer_values = {event}};
  }

  // Each cell's payload is its own layer values, so a read-back shows which cell a row belongs to.
  std::vector<int> payload_of(cell_index const& cell)
  {
    std::vector<int> payload;
    payload.reserve(cell.layer_values.size());
    for (auto const value : cell.layer_values) {
      payload.push_back(static_cast<int>(value));
    }
    return payload;
  }

  std::vector<std::string> ids_of(std::vector<cell_index> const& cells)
  {
    std::vector<std::string> ids;
    ids.reserve(cells.size());
    for (auto const& cell : cells) {
      ids.push_back(cell.id);
    }
    return ids;
  }

  // Writes one "prod" row per cell, in the given order.
  void write_cells(std::string const& file_name,
                   std::string const& creator,
                   std::vector<cell_index> const& cells)
  {
    auto writer = create_persistence_writer();
    REQUIRE(writer != nullptr);
    writer->configure_tech_settings(form::experimental::config::tech_setting_config{});
    auto const prod_place = make_placement(file_name, creator, "prod", technology);
    writer->create_containers({{prod_place, &typeid(std::vector<int>)}});
    for (auto const& cell : cells) {
      auto const payload = payload_of(cell);
      writer->register_write(
        identity(creator, "prod"), prod_place, &payload, typeid(std::vector<int>));
      writer->commit_place(prod_place, cell);
    }
    writer->finalize();
  }

  // Returns the value stored under key in a descriptor read back from a file, if both exist.
  std::optional<std::string> descriptor_value(
    std::optional<std::vector<std::pair<std::string, std::string>>> const& descriptor,
    std::string_view key)
  {
    if (!descriptor.has_value()) {
      return std::nullopt;
    }
    auto const found = std::ranges::find(
      *descriptor, key, [](auto const& entry) { return std::string_view{entry.first}; });
    if (found == descriptor->end()) {
      return std::nullopt;
    }
    return found->second;
  }

  token index_token_of(std::string const& file_name, std::string const& creator)
  {
    return token{file_name, build_full_label(row_space(creator), "index"), technology};
  }

  // Locates a cell through the index and reads the "prod" payload stored in its row.
  std::vector<int> read_cell(storage_reader& reader,
                             std::string const& file_name,
                             std::string const& creator,
                             std::string const& id)
  {
    form::experimental::config::tech_setting_config const settings{};
    auto const row = reader.get_index(index_token_of(file_name, creator), id, settings);
    void const* raw = nullptr;
    reader.read_container(
      token{file_name, build_full_label(row_space(creator), "prod"), technology, row},
      &raw,
      typeid(std::vector<int>),
      settings);
    std::unique_ptr<std::vector<int> const> const payload{
      static_cast<std::vector<int> const*>(raw)};
    REQUIRE(payload != nullptr);
    return *payload;
  }
}

int main(int const argc, char** const argv)
{
  Catch::Session session;

  std::string tech_string;
  using namespace Catch::Clara;
  auto cli =
    session.cli() | Opt(tech_string, "technology")["--technology"]("FORM technology backend");

  session.cli(cli);

  int const return_code = session.applyCommandLine(argc, argv);
  if (return_code != 0) {
    return return_code;
  }

  technology = form::test::get_technology(tech_string);

  return session.run();
}

TEST_CASE("storage_container read wrong type", "[form]")
{
  std::vector<int> primes = {2, 3, 5, 7, 11, 13, 17, 19};
  form::test::write(technology, primes);

  auto file = create_file(technology.major, form::test::test_file_name, 'i');
  auto container =
    create_read_container(technology, form::test::make_test_branch_name<std::vector<int>>());
  container->set_file(file);
  void const* data_ptr = nullptr;
  CHECK_THROWS_AS(container->read(0, &data_ptr, typeid(double)), std::runtime_error);
}

TEST_CASE("storage_container sharing an Association", "[form]")
{
  std::vector<float> pi_data(10, std::numbers::pi_v<float>);
  std::string index_data = "[event:1, segment:1]";

  form::test::write(technology, pi_data, index_data);

  auto [pi_result, index_result] = form::test::read<std::vector<float>, std::string>(technology);

  SECTION("float container") { CHECK(*pi_result == pi_data); }

  SECTION("index") { CHECK(*index_result == index_data); }
}

TEST_CASE("storage_container multiple containers in Association", "[form]")
{
  std::vector<float> pi_data(10, std::numbers::pi_v<float>);
  std::vector<int> magic_data(17);
  std::ranges::iota(magic_data, 42);
  std::string index_data = "[event:1, segment:1]";

  form::test::write(technology, pi_data, magic_data, index_data);

  auto [pi_result, magic_result, index_result] =
    form::test::read<std::vector<float>, std::vector<int>, std::string>(technology);

  SECTION("float container") { CHECK(*pi_result == pi_data); }

  SECTION("int container") { CHECK(*magic_result == magic_data); }

  SECTION("index data") { CHECK(*index_result == index_data); }
}

TEST_CASE("FORM Container setup error handling")
{
  auto file = create_file(technology.major, "testContainerErrorHandling.root", 'o');
  auto write_container = create_write_container(technology, "test/test_data");

  std::vector<float> test_data;
  void const* ptr_test_data = &test_data;
  auto const& type_info = typeid(test_data);

  SECTION("fill() before setup_write()")
  {
    CHECK_THROWS_AS(write_container->fill(ptr_test_data), std::runtime_error);
  }

  SECTION("commit() before setup_write()")
  {
    CHECK_THROWS_AS(write_container->commit(), std::runtime_error);
  }

  auto write_assoc_container =
    dynamic_pointer_cast<storage_associative_write_container>(write_container);
  if (write_assoc_container) {
    SECTION("fill() before set_parent()")
    {
      CHECK_THROWS_AS(write_container->setup_write(type_info), std::runtime_error);
      CHECK_THROWS_AS(write_container->fill(ptr_test_data), std::runtime_error);
    }

    SECTION("commit() before set_parent()")
    {
      CHECK_THROWS_AS(write_container->commit(), std::runtime_error);
    }

    SECTION("setup_write() before set_parent()")
    {
      CHECK_THROWS_AS(write_container->setup_write(type_info), std::runtime_error);
    }

    auto parent = create_write_association(technology, "test");
    parent->set_file(file);
    parent->setup_write(type_info);
    SECTION("commit() before fill() without setup_write()")
    {
      write_assoc_container->set_parent(parent);
      CHECK_THROWS_AS(write_container->commit(), std::runtime_error);
    }

    SECTION("commit() before fill() with setup_write()")
    {
      write_assoc_container->set_parent(parent);
      write_container->setup_write(type_info);
      CHECK_THROWS_AS(write_container->commit(), std::runtime_error);
    }

    SECTION("set_file() on parent with wrong file type")
    {
      std::shared_ptr<i_storage_file> const wrong_file(
        new storage_file("testContainerErrorHandling.root", 'o'));
      CHECK_THROWS_AS(parent->set_file(wrong_file), std::runtime_error);
    }
  }

  auto read_container = create_read_container(technology, "test/test_data");

  SECTION("read() before set_parent()")
  {
    CHECK_THROWS_AS(read_container->read(0, &ptr_test_data, type_info), std::runtime_error);
  }

  SECTION("mismatched file type")
  {
    std::shared_ptr<i_storage_file> const wrong_file(
      new storage_file("testContainerErrorHandling.root", 'o'));
    CHECK_THROWS_AS(read_container->set_file(wrong_file), std::runtime_error);
    CHECK_THROWS_AS(write_container->set_file(wrong_file), std::runtime_error);
  }

  auto associative_write =
    dynamic_pointer_cast<storage_associative_write_container>(write_container);
  if (associative_write) {
    SECTION("mismatched parent type")
    {
      std::shared_ptr<i_storage_write_container> const bad_write_parent(
        new storage_write_container("bad"));
      CHECK_THROWS_AS(associative_write->set_parent(bad_write_parent), std::runtime_error);
    }
  }
}

TEST_CASE("storage_writer: technology is part of a container's identity", "[form]")
{
  // The same file and container name may be used by different technologies. They must remain
  // distinct in write_containers_.
  std::string const file_name = "storage_writer_technology_key.root";
  std::string const container_name = "creator/product";
  placement const backed{file_name, container_name, technology};

  form::technology::id const generic_tech{};
  placement const generic{file_name, container_name, generic_tech};

  auto writer = create_storage_writer();
  form::experimental::config::tech_setting_config const settings;
  std::vector<float> data(4, 1.5F);
  auto const& type_info = typeid(data);

  auto create = [&writer, &settings](placement const& place) {
    std::vector<std::pair<placement, std::type_info const*>> const containers{{place, &type_info}};
    writer->create_containers(containers, settings);
  };

  create(backed);
  create(generic);

  CHECK(writer->fill_container(backed, &data, type_info) != invalid_row_id);
  CHECK(writer->fill_container(generic, &data, type_info) == invalid_row_id);

  writer->commit_containers(backed);
}

TEST_CASE("storage_writer: committing an unknown placement throws", "[form]")
{
  auto writer = create_storage_writer();
  std::vector<float> const data(1, 0.5F);
  placement const absent{"storage_writer_no_such_file.root", "creator/product", technology};
  CHECK_THROWS_AS(writer->commit_containers(absent), std::runtime_error);
}

namespace {
  template <class T>
  void test_fundamental(T const expected)
  {
    SECTION(form::test::get_type_name<T>())
    {
      form::test::write(technology, expected);
      auto const [result] = form::test::read<T>(technology);
      REQUIRE(result != nullptr);
      CHECK(*result == expected);
    }
  }
}

// The switch in root_tbranch_read_container.cpp::read() handles all 13 ROOT
// fundamental EDataType values. Each SECTION below exercises one distinct case
// by writing a branch with the matching ROOT leaf-type character and reading it
// back through the FORM read container.
//
// The switch's `default:` branch is a defensive guard against future ROOT
// EDataType values not yet in the enumeration; it is not reachable with the
// current ROOT release and is therefore not tested here.
TEST_CASE("Root branch read: fundamental scalar types round-trip", "[form]")
{
  test_fundamental('r');
  test_fundamental(static_cast<unsigned char>(200));
  test_fundamental(static_cast<short>(-1000));
  test_fundamental(static_cast<unsigned short>(60000));
  test_fundamental(-42000);
  test_fundamental(3000000000u);
  test_fundamental(-9000000000L);
  test_fundamental(9000000000UL);
  test_fundamental(-4000000000LL);
  test_fundamental(8000000000ULL);
  test_fundamental(std::numbers::pi_v<float>);
  test_fundamental(std::numbers::e);
  test_fundamental(true);
}

TEST_CASE("Root branch read: returns false when id exceeds entry count", "[form]")
{
  std::vector<int> data = {1, 2, 3};
  form::test::write(technology, data);

  auto file = create_file(technology.major, form::test::test_file_name, 'i');
  auto container =
    create_read_container(technology, form::test::make_test_branch_name<std::vector<int>>());
  container->set_file(file);
  void const* raw_ptr = nullptr;

  // One entry exists (id 0). id=2 strictly exceeds GetEntries()==1.
  CHECK_FALSE(container->read(2, &raw_ptr, typeid(std::vector<int>)));
}

TEST_CASE("Root branch read: throws when the named tree is absent from the file", "[form]")
{
  std::vector<int> data = {42};
  form::test::write(technology, data);

  auto file = create_file(technology.major, form::test::test_file_name, 'i');
  auto container = create_read_container(technology, "NonExistentTree/someBranch");
  container->set_file(file);
  void const* raw_ptr = nullptr;
  CHECK_THROWS_AS(container->read(0, &raw_ptr, typeid(std::vector<int>)), std::runtime_error);
}

TEST_CASE("Root branch read: throws when the named branch is absent from the tree", "[form]")
{
  std::vector<int> data = {42};
  form::test::write(technology, data);

  auto file = create_file(technology.major, form::test::test_file_name, 'i');
  auto container = create_read_container(
    technology, std::string(form::test::test_tree_name) + "/NonExistentBranch");
  container->set_file(file);
  void const* raw_ptr = nullptr;
  CHECK_THROWS_AS(container->read(0, &raw_ptr, typeid(std::vector<int>)), std::runtime_error);
}

TEST_CASE("Root branch read: throws for a type with no ROOT dictionary", "[form]")
{
  // A locally-defined struct has no ROOT reflection dictionary.
  // TDictionary::GetDictionary(typeid(local_type)) returns nullptr, which
  // exercises the "unsupported type" error path in read().
  struct local_type {};

  std::vector<int> data = {42};
  form::test::write(technology, data);

  auto file = create_file(technology.major, form::test::test_file_name, 'i');
  auto container =
    create_read_container(technology, form::test::make_test_branch_name<std::vector<int>>());
  container->set_file(file);
  void const* raw_ptr = nullptr;
  CHECK_THROWS_AS(container->read(0, &raw_ptr, typeid(local_type)), std::runtime_error);
}

TEST_CASE("Root TTree write container: fill and commit are not implemented", "[form]")
{
  auto file = create_file(technology.major, "testTTreeWriteOps.root", 'o');
  auto write_assoc = create_write_association(technology, "testTTreeWriteOpsTree");
  write_assoc->set_file(file);
  write_assoc->setup_write();

  void const* dummy = nullptr;
  CHECK_THROWS_AS(write_assoc->fill(dummy), std::runtime_error);
  CHECK_THROWS_AS(write_assoc->commit(), std::runtime_error);
}

TEST_CASE("Root TBranch fill: throws when TBranch::Fill() reports a write error", "[form]")
{
  // Exercises the defensive guard in root_tbranch_write_container_imp::fill():
  // TBranch::Fill() returns a negative value when a basket flush to disk fails, and
  // fill() must throw rather than hand back a row id for data that was never persisted.
  //
  // TBranch is ROOT_TTREE-specific, so this test hard-codes that technology instead of
  // using the (CLI-overridable) global `technology`, which may select ROOT_RNTUPLE.
  //
  // To provoke a deterministic write failure we (1) shrink the branch basket so that a
  // handful of fills force a basket flush to disk, and (2) mark the underlying TFile
  // non-writable so that flush fails and Fill() returns a negative value.
  auto const tech = form::technology::root_ttree;

  auto file = create_file(tech.major, "tbranch_fill_write_error.root", 'o');
  auto tree = create_write_association(tech, "faketree");
  auto branch = create_write_container(tech, "faketree/fakebranch");

  tree->set_file(file);
  tree->setup_write(typeid(double));

  auto branch_assoc = dynamic_pointer_cast<storage_associative_write_container>(branch);
  REQUIRE(branch_assoc != nullptr);
  branch_assoc->set_parent(tree);
  branch->set_file(file);
  branch->setup_write(typeid(double));

  // Reach the raw ROOT objects created through the factory wiring above.
  auto root_file = dynamic_pointer_cast<root_tfile_imp>(file);
  REQUIRE(root_file != nullptr);
  auto* root_tree = dynamic_cast<root_ttree_write_container_imp*>(tree.get());
  REQUIRE(root_tree != nullptr);

  TTree* raw_tree = root_tree->get_ttree();
  REQUIRE(raw_tree != nullptr);
  TBranch* raw_branch = raw_tree->GetBranch("fakebranch");
  REQUIRE(raw_branch != nullptr);

  // A tiny basket forces a flush after only a few fills. ROOT clamps the minimum to 100
  // bytes, so a handful of 8-byte doubles is enough to overflow it.
  raw_branch->SetBasketSize(100);

  // Make the file non-writable so the forced basket flush fails.
  std::shared_ptr<TFile> raw_tfile = root_file->get_tfile();
  REQUIRE(raw_tfile != nullptr);
  raw_tfile->SetWritable(false);

  // Keep filling until a basket flush is triggered; the flush cannot reach the read-only
  // file, TBranch::Fill() returns a negative value, and fill() surfaces it as a throw.
  double value = std::numbers::pi;
  CHECK_THROWS_AS(
    [&] {
      for (int i = 0; i < 100000; ++i) {
        branch->fill(&value);
      }
    }(),
    std::runtime_error);

  // Restore writability so container teardown (which writes the tree) does not error.
  raw_tfile->SetWritable(true);
}

TEST_CASE("root_tfile: descriptor write failures are reported, not swallowed", "[form]")
{
  std::vector<std::pair<std::string, std::string>> const entries{
    {std::string{descriptor_layout_version_key}, std::string{form_layout_version}},
    {std::string{descriptor_technologies_key}, "root_ttree,root_rntuple"}};

  auto const suffix = form::technology::to_string(technology);

  SECTION("no file attached")
  {
    root_tfile_imp file{"/nonexistent-directory-for-form-tests/x.root", 'o'};
    CHECK_THROWS_AS(file.write_descriptor(entries), std::runtime_error);
  }

  SECTION("file is not writable")
  {
    root_tfile_imp file{"form_descriptor_readonly_" + suffix + ".root", 'o'};
    auto raw = file.get_tfile();
    REQUIRE(raw != nullptr);

    raw->SetWritable(false);
    CHECK_THROWS_AS(file.write_descriptor(entries), std::runtime_error);

    raw->SetWritable(true);
  }

  SECTION("a writable file records the descriptor")
  {
    std::string const file_name = "form_descriptor_ok_" + suffix + ".root";
    std::string const object_name{descriptor_object_name};
    {
      root_tfile_imp file{file_name, 'o'};
      CHECK_NOTHROW(file.write_descriptor(entries));
    } // closing the TFile flushes the descriptor to disk

    std::unique_ptr<TFile> const reopened{TFile::Open(file_name.c_str(), "READ")};
    REQUIRE(reopened != nullptr);
    REQUIRE_FALSE(reopened->IsZombie());

    TKey const* const key = reopened->GetKey(object_name.c_str());
    REQUIRE(key != nullptr);
    CHECK(std::string{key->GetClassName()} == "vector<pair<string,string> >");

    // Read without any FORM machinery, as an outside tool would.
    std::unique_ptr<std::vector<std::pair<std::string, std::string>> const> const descriptor{
      reopened->Get<std::vector<std::pair<std::string, std::string>>>(object_name.c_str())};
    REQUIRE(descriptor != nullptr);
    CHECK(*descriptor == entries);
  }

  SECTION("a repeated key is rejected rather than silently dropped")
  {
    std::string const file_name = "form_descriptor_duplicate_" + suffix + ".root";
    std::vector<std::pair<std::string, std::string>> const repeated{
      {std::string{descriptor_layout_version_key}, std::string{form_layout_version}},
      {std::string{descriptor_technologies_key}, "root_ttree"},
      {std::string{descriptor_technologies_key}, "root_rntuple"}};

    root_tfile_imp file{file_name, 'o'};
    CHECK_THROWS_WITH(file.write_descriptor(repeated),
                      Catch::Matchers::ContainsSubstring("appears more than once"));

    // The write is refused outright, so the file holds no half-formed descriptor.
    CHECK_FALSE(file.read_descriptor().has_value());
  }
}

TEST_CASE("root_tfile: read_descriptor returns what write_descriptor stored", "[form]")
{
  std::vector<std::pair<std::string, std::string>> const entries{
    {std::string{descriptor_layout_version_key}, std::string{form_layout_version}},
    {std::string{descriptor_technologies_key}, "root_ttree,root_rntuple"}};
  std::string const object_name{descriptor_object_name};
  auto const suffix = form::technology::to_string(technology);

  SECTION("no file attached")
  {
    root_tfile_imp file{"/nonexistent-directory-for-form-tests/x.root", 'i'};
    CHECK_THROWS_AS(file.read_descriptor(), std::runtime_error);
  }

  SECTION("a file without a descriptor reads as none, not as an empty one")
  {
    std::string const file_name = "form_descriptor_absent_" + suffix + ".root";
    {
      root_tfile_imp const file{file_name, 'o'};
    }
    root_tfile_imp file{file_name, 'i'};
    CHECK_FALSE(file.read_descriptor().has_value());
  }

  SECTION("the entries come back in the order they were written")
  {
    std::string const file_name = "form_descriptor_read_" + suffix + ".root";

    // Deliberately not in key order: a backend that sorted or otherwise reordered the entries
    // would be visible here, where input already in key order would hide it.
    std::vector<std::pair<std::string, std::string>> const unsorted{
      {"zeta", "written first"},
      {std::string{descriptor_technologies_key}, "root_ttree,root_rntuple"},
      {"alpha", "written third"},
      {std::string{descriptor_layout_version_key}, std::string{form_layout_version}}};
    {
      root_tfile_imp file{file_name, 'o'};
      file.write_descriptor(unsorted);
    }
    root_tfile_imp file{file_name, 'i'};
    auto const read_back = file.read_descriptor();
    REQUIRE(read_back.has_value());
    auto const read_entries =
      read_back.value_or(std::vector<std::pair<std::string, std::string>>{});

    // Same entries, same values, same order.
    CHECK(read_entries == unsorted);

    auto const key_of = [](auto const& entry) { return std::string_view{entry.first}; };
    CHECK_FALSE(std::ranges::is_sorted(read_entries, {}, key_of));
  }

  SECTION("an empty descriptor is still a descriptor")
  {
    std::string const file_name = "form_descriptor_empty_" + suffix + ".root";
    {
      root_tfile_imp file{file_name, 'o'};
      file.write_descriptor({});
    }
    root_tfile_imp file{file_name, 'i'};
    CHECK(file.read_descriptor() == std::vector<std::pair<std::string, std::string>>{});
  }

  SECTION("a stored descriptor whose keys repeat is rejected on read")
  {
    std::string const file_name = "form_descriptor_repeated_key_" + suffix + ".root";
    {
      std::unique_ptr<TFile> const raw{TFile::Open(file_name.c_str(), "RECREATE")};
      REQUIRE(raw != nullptr);
      // Written straight to the file, past write()'s check, as a hand-made or damaged file
      // could be. The vector representation can hold a repeated key; a map could not.
      std::vector<std::pair<std::string, std::string>> const repeated{
        {std::string{descriptor_layout_version_key}, std::string{form_layout_version}},
        {std::string{descriptor_technologies_key}, "root_ttree"},
        {std::string{descriptor_technologies_key}, "root_rntuple"}};
      REQUIRE(raw->WriteObject(&repeated, object_name.c_str()) > 0);
    }
    root_tfile_imp file{file_name, 'i'};
    CHECK_THROWS_WITH(file.read_descriptor(),
                      Catch::Matchers::ContainsSubstring("appears more than once"));
  }

  SECTION("an object of the wrong type under the descriptor name is rejected")
  {
    std::string const file_name = "form_descriptor_wrong_type_" + suffix + ".root";
    {
      std::unique_ptr<TFile> const raw{TFile::Open(file_name.c_str(), "RECREATE")};
      REQUIRE(raw != nullptr);
      TNamed const impostor{object_name.c_str(), "not a descriptor"};
      REQUIRE(raw->WriteObject(&impostor, object_name.c_str()) > 0);
    }
    root_tfile_imp file{file_name, 'i'};
    CHECK_THROWS_WITH(file.read_descriptor(),
                      Catch::Matchers::ContainsSubstring("vector<pair<string,string> >"));
  }
}

TEST_CASE("root_descriptor: the dictionary guards report a build that cannot write", "[form]")
{
  // Neither failure can be produced from inside a working test binary, so the guards are
  // exercised directly rather than through a descriptor.
  CHECK_THROWS_WITH(require_descriptor_class(nullptr),
                    Catch::Matchers::ContainsSubstring("cannot resolve"));

  TClass const* const descriptor_type =
    TClass::GetClass<std::vector<std::pair<std::string, std::string>>>();
  REQUIRE(descriptor_type != nullptr);
  CHECK_NOTHROW(require_descriptor_class(descriptor_type));
  CHECK_NOTHROW(require_descriptor_dictionary(*descriptor_type));

  TClass const* const interpreted_only = TClass::GetClass("vector<pair<int,string> >");
  REQUIRE(interpreted_only != nullptr);
  CHECK(interpreted_only->GetCollectionProxy() != nullptr);
  CHECK_FALSE(interpreted_only->HasDictionary());
  CHECK_THROWS_WITH(require_descriptor_dictionary(*interpreted_only),
                    Catch::Matchers::ContainsSubstring("no compiled ROOT dictionary"));
}

TEST_CASE("storage_reader read_descriptor: a written file identifies its layout and technology",
          "[form]")
{
  std::string const file_name =
    "storage_reader_descriptor_" + form::technology::to_string(technology) + ".root";
  std::string const creator = "descriptor_creator";
  std::vector<cell_index> const cells{event_cell(4), event_cell(2)};
  write_cells(file_name, creator, cells);

  storage_reader reader;
  auto const descriptor = reader.read_descriptor(file_name, technology.major);
  REQUIRE(descriptor.has_value());

  CHECK(descriptor_value(descriptor, descriptor_layout_version_key) ==
        std::string{form_layout_version});

  // A single-technology file names just that technology, with the token FORM writes to disk.
  auto const technologies = descriptor_value(descriptor, descriptor_technologies_key);
  REQUIRE(technologies.has_value());
  auto const token = technologies.value_or(std::string{});
  CHECK(token == form::technology::on_disk_token(technology));

  // The on-disk token identifies the technology independently of its configuration name.
  CHECK(form::technology::from_on_disk_token(token) == technology);

  // The file opened for the descriptor is the one the reader goes on to read products from.
  for (auto const& cell : cells) {
    CHECK(read_cell(reader, file_name, creator, cell.id) == payload_of(cell));
  }
}

#ifdef USE_RNTUPLE_STORAGE
TEST_CASE("storage_reader read_descriptor: any minor of a mixed file's major reads its descriptor",
          "[form]")
{
  using form::technology::root_rntuple;
  using form::technology::root_ttree;

  std::string const file_name =
    "storage_reader_descriptor_mixed_" + form::technology::to_string(technology) + ".root";
  std::string const creator = "mixed_creator";
  {
    auto writer = create_persistence_writer();
    REQUIRE(writer != nullptr);
    writer->configure_tech_settings(form::experimental::config::tech_setting_config{});
    auto const ttree_place = make_placement(file_name, creator, "ttree_prod", root_ttree);
    auto const rntuple_place = make_placement(file_name, creator, "rntuple_prod", root_rntuple);
    writer->create_containers(
      {{ttree_place, &typeid(std::vector<int>)}, {rntuple_place, &typeid(std::vector<int>)}});
    auto const cell = event_cell(1);
    auto const payload = payload_of(cell);
    writer->register_write(
      identity(creator, "ttree_prod"), ttree_place, &payload, typeid(std::vector<int>));
    writer->commit_place(ttree_place, cell);
    writer->register_write(
      identity(creator, "rntuple_prod"), rntuple_place, &payload, typeid(std::vector<int>));
    writer->commit_place(rntuple_place, cell);
    writer->finalize();
  }

  for (auto const tech : {root_ttree, root_rntuple}) {
    CAPTURE(form::technology::to_string(tech));
    storage_reader reader;
    auto const descriptor = reader.read_descriptor(file_name, tech.major);
    CHECK(descriptor_value(descriptor, descriptor_technologies_key) ==
          std::string{"root_ttree,root_rntuple"});
  }
}
#endif

TEST_CASE("storage_reader read_descriptor: a file that cannot be opened is an error", "[form]")
{
  storage_reader reader;
  CHECK_THROWS_AS(
    reader.read_descriptor("/nonexistent-directory-for-form-tests/x.root", technology.major),
    std::runtime_error);
}

TEST_CASE("Persistence read: the technology comes from the descriptor, never from configuration",
          "[form]")
{
  using namespace form::experimental::config;

  std::string const file_name =
    "persistence_descriptor_minor_" + form::technology::to_string(technology) + ".root";
  std::string const creator = "descriptor_creator";
  std::vector<cell_index> const cells{make_cell(1, 1), make_cell(2, 0)};
  write_cells(file_name, creator, cells);

  // Only the file is configured; reading must take the technology from the file's descriptor.
  auto reader = create_persistence_reader();
  REQUIRE(reader != nullptr);
  reader->configure({file_name});
  reader->configure_tech_settings(tech_setting_config{});
  reader->prime(creator, test_stage, "prod", typeid(std::vector<int>));

  CHECK(reader->list_indices(creator, test_stage, "prod") == ids_of(cells));
  for (auto const& cell : cells) {
    void const* raw = nullptr;
    reader->read(creator, test_stage, "prod", cell.id, &raw, typeid(std::vector<int>));
    std::unique_ptr<std::vector<int> const> const read_back{
      static_cast<std::vector<int> const*>(raw)};
    REQUIRE(read_back != nullptr);
    CHECK(*read_back == payload_of(cell));
  }
}

TEST_CASE("Persistence read: a file without a layout descriptor is refused", "[form]")
{
  using namespace form::experimental::config;

  std::string const file_name =
    "persistence_no_descriptor_" + form::technology::to_string(technology) + ".root";
  {
    auto const file = create_file(technology.major, file_name, 'o');
  }

  auto reader = create_persistence_reader();
  REQUIRE(reader != nullptr);
  reader->configure({file_name});
  reader->configure_tech_settings(tech_setting_config{});
  CHECK_THROWS_AS(reader->prime("any_creator", test_stage, "prod", typeid(int)),
                  std::runtime_error);
}

TEST_CASE("Persistence read: a descriptor FORM cannot interpret is refused", "[form]")
{
  using namespace form::experimental::config;

  auto const refused = [](std::string const& file_name,
                          std::vector<std::pair<std::string, std::string>> const& entries) {
    {
      auto const file = create_file(technology.major, file_name, 'o');
      file->write_descriptor(entries);
    }
    auto reader = create_persistence_reader();
    REQUIRE(reader != nullptr);
    reader->configure({file_name});
    reader->configure_tech_settings(tech_setting_config{});
    CHECK_THROWS_AS(reader->prime("any_creator", test_stage, "prod", typeid(int)),
                    std::runtime_error);
  };

  auto const suffix = form::technology::to_string(technology) + ".root";
  std::string const version_key{descriptor_layout_version_key};
  std::string const technologies_key{descriptor_technologies_key};
  std::string const this_version{form_layout_version};

  refused("persistence_desc_no_version_" + suffix, {{technologies_key, "root_ttree"}});
  refused("persistence_desc_no_technology_" + suffix, {{version_key, this_version}});
  refused("persistence_desc_bad_version_" + suffix,
          {{version_key, "not-a-version"}, {technologies_key, "root_ttree"}});
  refused("persistence_desc_future_" + suffix,
          {{version_key, "99.0"}, {technologies_key, "root_ttree"}});
  refused("persistence_desc_unknown_tech_" + suffix,
          {{version_key, this_version}, {technologies_key, "nonsense"}});
}

TEST_CASE("Persistence read: a descriptor naming several technologies is valid", "[form]")
{
  using namespace form::experimental::config;

  std::string const version_key{descriptor_layout_version_key};
  std::string const technologies_key{descriptor_technologies_key};
  std::string const suffix = form::technology::to_string(technology) + ".root";

  auto const reader_for = [](std::string const& file_name,
                             std::vector<std::pair<std::string, std::string>> const& entries) {
    {
      auto const file = create_file(technology.major, file_name, 'o');
      file->write_descriptor(entries);
    }
    auto reader = create_persistence_reader();
    REQUIRE(reader != nullptr);
    reader->configure({file_name});
    reader->configure_tech_settings(tech_setting_config{});
    return reader;
  };

  using Catch::Matchers::ContainsSubstring;
  // prime() does not refuse several technologies; it looks the product up in their dictionaries.
  // This file has none, so the product is not found and both dictionaries are named.
  auto const both = reader_for("persistence_desc_multi_tech_" + suffix,
                               {{version_key, std::string{form_layout_version}},
                                {technologies_key, "root_ttree,root_rntuple"}});
  auto const ttree_dictionary = navigation_dictionary_name(form::technology::root_ttree);
  auto const rntuple_dictionary = navigation_dictionary_name(form::technology::root_rntuple);
  CHECK_THROWS_WITH(both->prime("any_creator", test_stage, "prod", typeid(int)),
                    ContainsSubstring("holds no product 'prod'") &&
                      ContainsSubstring(ttree_dictionary) && ContainsSubstring(rntuple_dictionary));
  // The index-based path also locates the product first, so it reports the same missing product.
  // Its refusal of several technologies is covered where the product exists (navigation read test).
  void const* raw = nullptr;
  CHECK_THROWS_WITH(both->read("any_creator", test_stage, "prod", "[]", &raw, typeid(int)),
                    ContainsSubstring("holds no product 'prod'"));

  // Multiple technologies do not bypass layout version validation.
  auto const future =
    reader_for("persistence_desc_multi_future_" + suffix,
               {{version_key, "99.0"}, {technologies_key, "root_ttree,root_rntuple"}});
  CHECK_THROWS_WITH(future->prime("any_creator", test_stage, "prod", typeid(int)),
                    ContainsSubstring("layout version"));
}

TEST_CASE("Persistence round-trip: every listed cell reads back its own payload", "[form]")
{
  using namespace form::experimental::config;

  std::string const file_name =
    "persistence_roundtrip_" + form::technology::to_string(technology) + ".root";
  std::string const creator = "roundtrip_creator";
  std::vector<cell_index> const cells{make_cell(3, 1), make_cell(1, 2), make_cell(2, 0)};
  write_cells(file_name, creator, cells);

  auto reader = create_persistence_reader();
  REQUIRE(reader != nullptr);
  reader->configure({file_name});
  reader->configure_tech_settings(tech_setting_config{});
  reader->prime(creator, test_stage, "prod", typeid(std::vector<int>));

  CHECK(reader->list_indices(creator, test_stage, "prod") == ids_of(cells));
  for (auto const& cell : cells) {
    void const* raw = nullptr;
    reader->read(creator, test_stage, "prod", cell.id, &raw, typeid(std::vector<int>));
    std::unique_ptr<std::vector<int> const> const read_back{
      static_cast<std::vector<int> const*>(raw)};
    REQUIRE(read_back != nullptr);
    CHECK(*read_back == payload_of(cell));
  }
}

TEST_CASE("Persistence read: a single input file refuses a product it does not hold", "[form]")
{
  using namespace form::experimental::config;
  using Catch::Matchers::ContainsSubstring;

  std::string const file_name =
    "persistence_single_file_missing_" + form::technology::to_string(technology) + ".root";
  std::string const creator = "single_file_creator";
  std::vector<cell_index> const cells{make_cell(1, 0), make_cell(2, 0)};
  write_cells(file_name, creator, cells);

  auto reader = create_persistence_reader();
  REQUIRE(reader != nullptr);
  reader->configure({file_name});
  reader->configure_tech_settings(tech_setting_config{});

  // The legacy index container is shared by the stream's products, so the label must be checked.
  CHECK_THROWS_WITH(reader->list_indices(creator, test_stage, "missing"),
                    ContainsSubstring("holds no product 'missing'"));
  void const* raw = nullptr;
  CHECK_THROWS_WITH(
    reader->read(creator, test_stage, "missing", cells.front().id, &raw, typeid(std::vector<int>)),
    ContainsSubstring("holds no product 'missing'"));

  // The product the file holds is unaffected.
  CHECK(reader->list_indices(creator, test_stage, "prod") == ids_of(cells));
}

TEST_CASE("Persistence read: each product is located in the input file that holds it", "[form]")
{
  using namespace form::experimental::config;
  using Catch::Matchers::ContainsSubstring;

  auto const tech = form::technology::to_string(technology);
  std::string const file_a = "persistence_input_files_a_" + tech + ".root";
  std::string const file_b = "persistence_input_files_b_" + tech + ".root";
  std::string const file_c = "persistence_input_files_c_" + tech + ".root";
  std::vector<cell_index> const cells_a{make_cell(1, 0), make_cell(2, 0)};
  std::vector<cell_index> const cells_b{make_cell(3, 1)};
  write_cells(file_a, "creator_a", cells_a);
  write_cells(file_b, "creator_b", cells_b);
  write_cells(file_c, "creator_a", cells_b);

  auto const reader_of_files = [](std::vector<std::string> const& files) {
    auto reader = create_persistence_reader();
    REQUIRE(reader != nullptr);
    reader->configure(files);
    reader->configure_tech_settings(tech_setting_config{});
    return reader;
  };
  auto const read_back = [](std::unique_ptr<std::vector<int> const>& out, void const* raw) {
    out.reset(static_cast<std::vector<int> const*>(raw));
    return out != nullptr;
  };

  auto const reader = reader_of_files({file_a, file_b});
  for (auto const& [creator, cells] : {std::pair{std::string{"creator_a"}, cells_a},
                                       std::pair{std::string{"creator_b"}, cells_b}}) {
    reader->prime(creator, test_stage, "prod", typeid(std::vector<int>));
    CHECK(reader->list_indices(creator, test_stage, "prod") == ids_of(cells));
    for (auto const& cell : cells) {
      std::unique_ptr<std::vector<int> const> by_cell;
      std::unique_ptr<std::vector<int> const> by_index;
      void const* raw = nullptr;
      reader->read(creator, test_stage, "prod", cell, &raw, typeid(std::vector<int>));
      REQUIRE(read_back(by_cell, raw));
      CHECK(*by_cell == payload_of(cell));
      reader->read(creator, test_stage, "prod", cell.id, &raw, typeid(std::vector<int>));
      REQUIRE(read_back(by_index, raw));
      CHECK(*by_index == payload_of(cell));
    }
  }

  CHECK_THROWS_WITH(reader->prime("nobody", test_stage, "prod", typeid(std::vector<int>)),
                    ContainsSubstring("no input file holds") && ContainsSubstring(file_a) &&
                      ContainsSubstring(file_b));

  // Current limitation: a product held by several files is refused, even though file_a and file_c
  // hold disjoint cells.
  auto const ambiguous = reader_of_files({file_a, file_c});
  CHECK_THROWS_WITH(ambiguous->prime("creator_a", test_stage, "prod", typeid(std::vector<int>)),
                    ContainsSubstring("several input files hold") && ContainsSubstring(file_a) &&
                      ContainsSubstring(file_c));
}

TEST_CASE("Persistence read: every product in the input files is listed", "[form]")
{
  using namespace form::experimental::config;

  auto const tech = form::technology::to_string(technology);
  std::string const file_a = "persistence_listing_a_" + tech + ".root";
  std::string const file_b = "persistence_listing_b_" + tech + ".root";
  std::string const file_c = "persistence_listing_c_" + tech + ".root";
  write_cells(file_a, "creator_a", {make_cell(1, 0), make_cell(2, 0)});
  write_cells(file_b, "creator_b", {event_cell(3)});
  write_cells(file_c, "creator_a", {make_cell(3, 1)});

  // Configured in an order that is not alphabetical: the listing follows the configuration.
  auto reader = create_persistence_reader();
  REQUIRE(reader != nullptr);
  reader->configure({file_c, file_a, file_b});
  reader->configure_tech_settings(tech_setting_config{});

  // Nothing is requested or read first; the listing comes from the files' dictionaries alone.
  auto const contents = reader->list_products();
  auto const listed = [&](std::string const& file_name,
                          std::string const& creator,
                          cell_hierarchy const& hierarchy) {
    return stored_product{.file_name = file_name,
                          .identity = identity(creator, "prod"),
                          .locations = {stored_location{
                            .technology = technology, .hierarchy_key = hierarchy_key(hierarchy)}}};
  };
  cell_hierarchy const segments{{"event", "segment"}};
  CHECK(contents.products == std::vector{listed(file_c, "creator_a", segments),
                                         listed(file_a, "creator_a", segments),
                                         listed(file_b, "creator_b", cell_hierarchy{{"event"}})});
  CHECK(contents.unreadable.empty());

  // A product held by two files is listed for both, though reading it is refused.
  CHECK_THROWS_WITH(reader->prime("creator_a", test_stage, "prod", typeid(std::vector<int>)),
                    Catch::Matchers::ContainsSubstring("several input files hold"));
  // Listing again gives the same answer from the cached catalogs.
  CHECK(reader->list_products().products == contents.products);
}

TEST_CASE("Persistence read: listing refuses a file that is not a readable FORM file", "[form]")
{
  using namespace form::experimental::config;
  using Catch::Matchers::ContainsSubstring;

  auto reader = create_persistence_reader();
  REQUIRE(reader != nullptr);
  reader->configure({"persistence_listing_no_such_file.root"});
  reader->configure_tech_settings(tech_setting_config{});
  CHECK_THROWS(reader->list_products());
}

TEST_CASE("storage_reader get_index: cells written out of order resolve to their own rows",
          "[form]")
{
  auto const tech = form::technology::to_string(technology);
  std::string const creator = "unordered_creator";

  // Each cell must resolve to the row it was written to and read back its own payload.
  auto const check_cells = [&creator](std::string const& file_name,
                                      std::vector<cell_index> const& cells) {
    write_cells(file_name, creator, cells);
    storage_reader reader;
    form::experimental::config::tech_setting_config const settings{};
    CHECK(reader.list_indices(index_token_of(file_name, creator), settings) == ids_of(cells));
    for (std::size_t row = 0; row != cells.size(); ++row) {
      CHECK(reader.get_index(index_token_of(file_name, creator), cells[row].id, settings) == row);
      CHECK(read_cell(reader, file_name, creator, cells[row].id) == payload_of(cells[row]));
    }
  };

  SECTION("single layer")
  {
    // [event:N] is not row N: neither the write order nor the numbering (from 1000) follows rows.
    check_cells("storage_reader_unordered_single_" + tech + ".root",
                {event_cell(5), event_cell(2), event_cell(7), event_cell(0), event_cell(1000)});
  }
  SECTION("multiple layers")
  {
    check_cells("storage_reader_unordered_multi_" + tech + ".root",
                {make_cell(3, 1), make_cell(1, 2), make_cell(2, 0)});
  }
}

TEST_CASE("storage_reader get_index: the job cell resolves through the index", "[form]")
{
  std::string const file_name =
    "storage_reader_job_cell_" + form::technology::to_string(technology) + ".root";
  std::string const creator = "job_cell_creator";
  write_cells(file_name, creator, {cell_index{.id = "[]"}});

  storage_reader reader;
  CHECK(reader.get_index(index_token_of(file_name, creator), "[]", {}) == 0);
  CHECK(read_cell(reader, file_name, creator, "[]").empty());
}

TEST_CASE("storage_reader read columns: navigation table and product dictionary", "[form]")
{
  std::string const file_name =
    "storage_reader_columns_" + form::technology::to_string(technology) + ".root";
  std::string const creator = "columns_creator";
  // Written out of cell order; the navigation table is ordered by layer values.
  std::vector<cell_index> const cells{make_cell(3, 1), make_cell(1, 2), make_cell(2, 0)};
  write_cells(file_name, creator, cells);

  storage_reader reader;
  form::experimental::config::tech_setting_config const settings{};
  auto const column = [&file_name](std::string const& container, std::string const& name) {
    return token{file_name, build_full_label(container, name), technology};
  };

  SECTION("navigation table")
  {
    auto const table = navigation_table_name(cells.front().hierarchy, technology);
    auto const events = reader.read_uint64_column(column(table, "event"), settings);
    auto const segments = reader.read_uint64_column(column(table, "segment"), settings);
    auto const rows = reader.read_uint64_column(
      column(table, navigation_row_column(creator, test_stage)), settings);

    CHECK(events == std::vector<std::uint64_t>{1, 2, 3});
    CHECK(segments == std::vector<std::uint64_t>{2, 0, 1});
    // Each cell's payload row is the position it was written at.
    CHECK(rows == std::vector<std::uint64_t>{1, 2, 0});

    // The navigated row holds the payload of the cell named by the layer columns.
    for (std::size_t i = 0; i != rows.size(); ++i) {
      void const* raw = nullptr;
      reader.read_container(
        token{file_name, build_full_label(row_space(creator), "prod"), technology, rows[i]},
        &raw,
        typeid(std::vector<int>),
        settings);
      std::unique_ptr<std::vector<int> const> const payload{
        static_cast<std::vector<int> const*>(raw)};
      REQUIRE(payload != nullptr);
      CHECK(*payload ==
            std::vector<int>{static_cast<int>(events[i]), static_cast<int>(segments[i])});
    }
  }

  SECTION("product dictionary")
  {
    auto const dictionary = navigation_dictionary_name(technology);
    auto const entry = [&](std::string const& name) {
      return reader.read_string_column(column(dictionary, name), settings);
    };
    using strings = std::vector<std::string>;
    CHECK(entry("product_name") == strings{"prod"});
    CHECK(entry("creator") == strings{creator});
    CHECK(entry("stage") == strings{test_stage});
    CHECK(entry("container_name") == strings{build_full_label(row_space(creator), "prod")});
    CHECK(entry("hierarchy_key") == strings{"event_segment"});
    CHECK(entry("navigation_container") ==
          strings{navigation_table_name(cells.front().hierarchy, technology)});
    CHECK(entry("navigation_column") == strings{navigation_row_column(creator, test_stage)});
  }

  SECTION("index container")
  {
    auto const index = column(row_space(creator), "index");
    CHECK(reader.read_string_column(index, settings) == ids_of(cells));
    CHECK(reader.list_indices(index, settings) == ids_of(cells));
  }

  SECTION("a column is read only as the type it stores")
  {
    auto const table = navigation_table_name(cells.front().hierarchy, technology);
    auto const numbers = column(table, "event");
    auto const names = column(navigation_dictionary_name(technology), "product_name");
    std::vector<std::uint64_t> const events{1, 2, 3};

    // A matching read first, then a mismatched one, then the matching type again.
    storage_reader first_match;
    CHECK(first_match.read_uint64_column(numbers, settings) == events);
    CHECK_THROWS(first_match.read_string_column(numbers, settings));
    CHECK(first_match.read_uint64_column(numbers, settings) == events);
    CHECK(first_match.read_string_column(names, settings) == std::vector<std::string>{"prod"});
    CHECK_THROWS(first_match.read_uint64_column(names, settings));
    CHECK(first_match.read_string_column(names, settings) == std::vector<std::string>{"prod"});

    // A mismatched read first must not leave anything behind for a later read.
    storage_reader first_mismatch;
    CHECK_THROWS(first_mismatch.read_string_column(numbers, settings));
    CHECK(first_mismatch.read_uint64_column(numbers, settings) == events);
    CHECK_THROWS(first_mismatch.read_uint64_column(names, settings));
    CHECK(first_mismatch.read_string_column(names, settings) == std::vector<std::string>{"prod"});
  }

  SECTION("a missing table or column throws")
  {
    auto const table = navigation_table_name(cells.front().hierarchy, technology);
    CHECK_THROWS(reader.read_uint64_column(column(table, "no_such_column"), settings));
    CHECK_THROWS(reader.read_string_column(column("nav_no_such_table", "product_name"), settings));
  }
}

TEST_CASE("storage_reader get_index: index maps are kept per file", "[form]")
{
  auto const tech = form::technology::to_string(technology);
  std::string const first_file = "storage_reader_per_file_a_" + tech + ".root";
  std::string const second_file = "storage_reader_per_file_b_" + tech + ".root";
  // Same creator and stage, so both files hold an index container of the same name.
  std::string const creator = "per_file_creator";
  std::vector<cell_index> const first_cells{event_cell(0), event_cell(1), event_cell(2)};
  std::vector<cell_index> const second_cells{event_cell(2), event_cell(0), event_cell(3)};
  write_cells(first_file, creator, first_cells);
  write_cells(second_file, creator, second_cells);

  storage_reader reader;
  form::experimental::config::tech_setting_config const settings{};
  // Alternate between the files with one reader so that a shared index map would be reused.
  for (std::size_t row = 0; row != first_cells.size(); ++row) {
    for (auto const& [file_name, cells] :
         {std::pair{first_file, first_cells}, std::pair{second_file, second_cells}}) {
      CHECK(reader.get_index(index_token_of(file_name, creator), cells[row].id, settings) == row);
      CHECK(read_cell(reader, file_name, creator, cells[row].id) == payload_of(cells[row]));
    }
  }
  CHECK(reader.list_indices(index_token_of(first_file, creator), settings) == ids_of(first_cells));
  CHECK(reader.list_indices(index_token_of(second_file, creator), settings) ==
        ids_of(second_cells));
  CHECK_THROWS_AS(reader.get_index(index_token_of(first_file, creator), "[event:3]", settings),
                  std::runtime_error);
}

TEST_CASE("Navigation rows: a sparse stream's rows come from the navigation table", "[form]")
{
  using namespace form::experimental::config;

  std::string const file_name =
    "navigation_rows_" + form::technology::to_string(technology) + ".root";
  auto const* const type = &typeid(std::vector<int>);
  std::vector<cell_index> const all_cells{
    make_cell(1, 0), make_cell(1, 1), make_cell(2, 0), make_cell(2, 1)};
  // The sparse stream writes only some of the cells the full stream writes.
  std::vector<cell_index> const sparse_cells{make_cell(1, 1), make_cell(2, 0)};
  auto const writes_sparse = [&sparse_cells](cell_index const& cell) {
    return std::ranges::find(sparse_cells, cell.id, &cell_index::id) != sparse_cells.end();
  };

  auto const full_place = make_placement(file_name, "full", "prod", technology);
  auto const sparse_place = make_placement(file_name, "sparse", "prod", technology);
  {
    auto writer = create_persistence_writer();
    writer->configure_tech_settings(tech_setting_config{});
    writer->create_containers({{full_place, type}, {sparse_place, type}});
    for (auto const& cell : all_cells) {
      auto const payload = payload_of(cell);
      writer->register_write(identity("full", "prod"), full_place, &payload, *type);
      writer->commit_place(full_place, cell);
      if (writes_sparse(cell)) {
        writer->register_write(identity("sparse", "prod"), sparse_place, &payload, *type);
        writer->commit_place(sparse_place, cell);
      }
    }
    writer->finalize();
  }

  // The path a reader takes: the catalog locates the product for the cell's hierarchy, and the
  // navigation table's layer columns plus the product's stream column give its rows.
  storage_reader storage;
  tech_setting_config const settings{};
  auto const catalog = load_navigation_catalog(storage, file_name, {technology}, settings);
  auto const& hierarchy = all_cells.front().hierarchy;
  auto const column = [&](std::string const& table, std::string const& name) {
    return storage.read_uint64_column(token{file_name, build_full_label(table, name), technology},
                                      settings);
  };
  auto const rows_for = [&](std::string const& creator, cell_hierarchy const& cells_hierarchy) {
    auto const& location = catalog.select(identity(creator, "prod"), cells_hierarchy);
    std::vector<std::vector<std::uint64_t>> layers;
    for (std::size_t position = 0; position != cells_hierarchy.layer_names.size(); ++position) {
      layers.push_back(column(location.navigation_container,
                              layer_column_name(cells_hierarchy.layer_names[position], position)));
    }
    return navigation_rows{location.navigation_container,
                           layers,
                           column(location.navigation_container, location.navigation_column)};
  };
  auto const full = rows_for("full", hierarchy);
  auto const sparse = rows_for("sparse", hierarchy);
  REQUIRE(full.cell_count() == all_cells.size());

  auto const payload_at = [&](placement const& place, std::uint64_t const row) {
    void const* raw = nullptr;
    storage.read_container(
      token{file_name, place.container_name(), technology, row}, &raw, *type, settings);
    std::unique_ptr<std::vector<int> const> const payload{
      static_cast<std::vector<int> const*>(raw)};
    REQUIRE(payload != nullptr);
    return *payload;
  };

  // The row the table gives for a cell is the row holding that cell's payload.
  for (auto const& cell : all_cells) {
    CAPTURE(cell.id);
    auto const in_full = full.find(cell.layer_values);
    REQUIRE(in_full.presence == cell_presence::present);
    CHECK(payload_at(full_place, in_full.row) == payload_of(cell));

    auto const in_sparse = sparse.find(cell.layer_values);
    if (writes_sparse(cell)) {
      REQUIRE(in_sparse.presence == cell_presence::present);
      CHECK(payload_at(sparse_place, in_sparse.row) == payload_of(cell));
    } else {
      CHECK(in_sparse.presence == cell_presence::absent);
    }
  }

  // A cell neither stream wrote is not in the table at all.
  CHECK(sparse.find(make_cell(3, 0).layer_values).presence == cell_presence::not_in_table);

  // A hierarchy that only shares the table's flattened key does not name its layer columns.
  CHECK_THROWS(rows_for("full", cell_hierarchy{{"event_segment"}}));
}

namespace {
  std::unique_ptr<i_persistence_reader> reader_of(std::string const& file_name)
  {
    auto reader = create_persistence_reader();
    REQUIRE(reader != nullptr);
    reader->configure({file_name});
    reader->configure_tech_settings(form::experimental::config::tech_setting_config{});
    return reader;
  }

  std::vector<int> take_payload(void const* raw)
  {
    std::unique_ptr<std::vector<int> const> const payload{
      static_cast<std::vector<int> const*>(raw)};
    REQUIRE(payload != nullptr);
    return *payload;
  }

  std::vector<int> read_through_navigation(i_persistence_reader& reader,
                                           product_identity const& product,
                                           cell_index const& cell)
  {
    void const* raw = nullptr;
    reader.read(
      product.creator, product.stage, product.label, cell, &raw, typeid(std::vector<int>));
    return take_payload(raw);
  }

  std::vector<int> read_through_index(i_persistence_reader& reader,
                                      product_identity const& product,
                                      std::string const& id)
  {
    void const* raw = nullptr;
    reader.read(product.creator, product.stage, product.label, id, &raw, typeid(std::vector<int>));
    return take_payload(raw);
  }
}

TEST_CASE("Navigation read: every cell reads back its own payload, as through the index", "[form]")
{
  std::string const file_name =
    "navigation_read_" + form::technology::to_string(technology) + ".root";
  std::string const creator = "navigation_creator";
  std::vector<cell_index> const cells{make_cell(3, 1), make_cell(1, 2), make_cell(2, 0)};
  write_cells(file_name, creator, cells);

  auto const reader = reader_of(file_name);
  auto const prod = identity(creator, "prod");
  // Two passes: the first loads the navigation tables, the second reads from what was loaded.
  for (int pass = 0; pass != 2; ++pass) {
    for (auto const& cell : cells) {
      CAPTURE(pass, cell.id);
      CHECK(read_through_navigation(*reader, prod, cell) == payload_of(cell));
      // The index path still reads the same payload alongside navigation.
      CHECK(read_through_index(*reader, prod, cell.id) == payload_of(cell));
    }
  }
}

TEST_CASE("Navigation read: a product is resolved by creator, stage and label", "[form]")
{
  using namespace form::experimental::config;

  std::string const file_name =
    "navigation_read_identity_" + form::technology::to_string(technology) + ".root";
  auto const* const type = &typeid(std::vector<int>);
  // Every stream writes a product labelled "hits"; only its creator and stage tell them apart.
  std::vector<product_identity> const streams{identity("tracker", "hits", "stage1"),
                                              identity("tracker", "hits", "stage2"),
                                              identity("shower", "hits", "stage1")};
  std::vector<std::uint64_t> const events{1, 2};
  auto const payload = [](std::size_t stream, std::uint64_t event) {
    return std::vector<int>{static_cast<int>(stream), static_cast<int>(event)};
  };
  {
    auto writer = create_persistence_writer();
    writer->configure_tech_settings(tech_setting_config{});
    for (auto const& stream : streams) {
      writer->create_containers(
        {{make_placement(file_name, stream.creator, "hits", technology, stream.stage), type}});
    }
    for (std::size_t s = 0; s != streams.size(); ++s) {
      auto const place =
        make_placement(file_name, streams[s].creator, "hits", technology, streams[s].stage);
      for (auto const event : events) {
        auto const data = payload(s, event);
        writer->register_write(streams[s], place, &data, *type);
        writer->commit_place(place, make_cell(event, 0));
      }
    }
    writer->finalize();
  }

  auto const reader = reader_of(file_name);
  for (std::size_t s = 0; s != streams.size(); ++s) {
    for (auto const event : events) {
      CAPTURE(streams[s].creator, streams[s].stage, event);
      CHECK(read_through_navigation(*reader, streams[s], make_cell(event, 0)) == payload(s, event));
    }
  }

  // A label alone does not identify a product: creator and stage must match too.
  using Catch::Matchers::ContainsSubstring;
  CHECK_THROWS_WITH(
    read_through_navigation(*reader, identity("vertexer", "hits", "stage1"), make_cell(1, 0)),
    ContainsSubstring("holds no product 'hits' from creator 'vertexer'"));
  CHECK_THROWS_WITH(
    read_through_navigation(*reader, identity("tracker", "hits", "stage3"), make_cell(1, 0)),
    ContainsSubstring("at stage 'stage3'"));
  // A product the file does not hold is refused by the file's catalog, not by configuration.
  CHECK_THROWS_WITH(
    read_through_navigation(*reader, identity("tracker", "tracks", "stage1"), make_cell(1, 0)),
    ContainsSubstring("holds no product 'tracks' from creator 'tracker'"));
}

TEST_CASE("Navigation read: an absent or unrecorded cell is refused, not read", "[form]")
{
  using namespace form::experimental::config;
  using Catch::Matchers::ContainsSubstring;

  std::string const file_name =
    "navigation_read_sparse_" + form::technology::to_string(technology) + ".root";
  auto const* const type = &typeid(std::vector<int>);
  std::vector<cell_index> const all_cells{make_cell(1, 0), make_cell(1, 1), make_cell(2, 0)};
  auto const full_place = make_placement(file_name, "full", "prod", technology);
  auto const sparse_place = make_placement(file_name, "sparse", "prod", technology);
  {
    auto writer = create_persistence_writer();
    writer->configure_tech_settings(tech_setting_config{});
    writer->create_containers({{full_place, type}, {sparse_place, type}});
    for (auto const& cell : all_cells) {
      auto const payload = payload_of(cell);
      writer->register_write(identity("full", "prod"), full_place, &payload, *type);
      writer->commit_place(full_place, cell);
      // The sparse stream writes only the middle cell.
      if (cell.id == all_cells[1].id) {
        writer->register_write(identity("sparse", "prod"), sparse_place, &payload, *type);
        writer->commit_place(sparse_place, cell);
      }
    }
    writer->finalize();
  }

  auto const reader = reader_of(file_name);
  auto const full = identity("full", "prod");
  auto const sparse = identity("sparse", "prod");

  CHECK(read_through_navigation(*reader, sparse, all_cells[1]) == payload_of(all_cells[1]));
  // Absent: the table records the cell, but the sparse stream wrote nothing there.
  CHECK_THROWS_WITH(read_through_navigation(*reader, sparse, all_cells[0]),
                    ContainsSubstring("for data cell " + all_cells[0].id) &&
                      ContainsSubstring("stream wrote nothing there"));
  // Not in table: no stream wrote the cell.
  CHECK_THROWS_WITH(read_through_navigation(*reader, full, make_cell(3, 0)),
                    ContainsSubstring("does not record the cell"));
  // A refused cell does not disturb later reads.
  for (auto const& cell : all_cells) {
    CHECK(read_through_navigation(*reader, full, cell) == payload_of(cell));
  }

  // A cell whose layer names and values disagree is refused before any lookup.
  cell_index const inconsistent{
    .id = "[event:1]", .hierarchy = {{"event", "segment"}}, .layer_values = {1}};
  CHECK_THROWS_WITH(read_through_navigation(*reader, full, inconsistent),
                    ContainsSubstring("layer names but"));
  // A hierarchy sharing only the table's flattened key cannot read its layer columns.
  cell_index const flattened{
    .id = "[event_segment:1]", .hierarchy = {{"event_segment"}}, .layer_values = {1}};
  CHECK_THROWS_WITH(read_through_navigation(*reader, full, flattened),
                    ContainsSubstring("cannot read column 'event_segment'"));
}

TEST_CASE("Navigation read: one product at the job, [event] and [event, segment] hierarchies",
          "[form]")
{
  std::string const file_name =
    "navigation_read_hierarchies_" + form::technology::to_string(technology) + ".root";
  auto const place = make_placement(file_name, "tracker", "hits", technology);
  cell_index const job_cell{.id = "[]", .hierarchy = {}, .layer_values = {}};
  std::vector<cell_index> const cells{
    job_cell, event_cell(1), make_cell(1, 0), event_cell(2), make_cell(1, 1)};
  {
    auto writer = create_persistence_writer();
    writer->configure_tech_settings(form::experimental::config::tech_setting_config{});
    writer->create_containers({{place, &typeid(std::vector<int>)}});
    for (auto const& cell : cells) {
      auto const payload = payload_of(cell);
      writer->register_write(
        identity("tracker", "hits"), place, &payload, typeid(std::vector<int>));
      writer->commit_place(place, cell);
    }
    writer->finalize();
  }

  // Each hierarchy has its own navigation table, but all of them locate rows of one container.
  auto const reader = reader_of(file_name);
  for (auto const& cell : cells) {
    CAPTURE(cell.id);
    CHECK(read_through_navigation(*reader, identity("tracker", "hits"), cell) == payload_of(cell));
  }
}

TEST_CASE("Persistence read: concurrent first reads through one reader", "[form]")
{
  // form_source shares one reader among its products' providers, which may run in parallel.
  std::string const file_name =
    "persistence_concurrent_" + form::technology::to_string(technology) + ".root";
  std::string const creator = "concurrent";
  auto const* const type = &typeid(std::vector<int>);
  std::size_t const products = 6;
  std::uint64_t const events = 40;
  auto const label_of = [](std::size_t p) { return "p" + std::to_string(p); };
  auto const payload = [](std::size_t p, std::uint64_t event) {
    return std::vector<int>{static_cast<int>(p), static_cast<int>(event)};
  };
  {
    auto writer = create_persistence_writer();
    writer->configure_tech_settings(form::experimental::config::tech_setting_config{});
    std::vector<std::pair<placement, std::type_info const*>> containers;
    for (std::size_t p = 0; p != products; ++p) {
      containers.emplace_back(make_placement(file_name, creator, label_of(p), technology), type);
    }
    writer->create_containers(containers);
    for (std::uint64_t event = 0; event != events; ++event) {
      std::vector<std::vector<int>> record;
      record.reserve(products);
      for (std::size_t p = 0; p != products; ++p) {
        record.push_back(payload(p, event));
        writer->register_write(identity(creator, label_of(p)),
                               make_placement(file_name, creator, label_of(p), technology),
                               &record.back(),
                               *type);
      }
      writer->commit_place(make_placement(file_name, creator, label_of(0), technology),
                           event_cell(event));
    }
    writer->finalize();
  }

  // Fresh readers ensure that concurrent first calls also exercise cache initialization.
  for (int round = 0; round != 5; ++round) {
    auto const reader = reader_of(file_name);
    // Catch2 assertions are not thread-safe: workers record failures, the main thread checks.
    std::vector<std::string> failures(2 * products);
    std::latch start{static_cast<std::ptrdiff_t>(2 * products)};
    {
      std::vector<std::jthread> workers;
      for (std::size_t w = 0; w != 2 * products; ++w) {
        workers.emplace_back([&, w] {
          auto const p = w % products;
          bool const by_navigation = w < products;
          start.arrive_and_wait();
          try {
            if (by_navigation) {
              reader->prime(creator, test_stage, label_of(p), *type);
            }
            for (std::uint64_t event = 0; event != events; ++event) {
              auto const cell = event_cell(event);
              void const* raw = nullptr;
              if (by_navigation) {
                reader->read(creator, test_stage, label_of(p), cell, &raw, *type);
              } else {
                reader->read(creator, test_stage, label_of(p), cell.id, &raw, *type);
              }
              std::unique_ptr<std::vector<int> const> const read_back{
                static_cast<std::vector<int> const*>(raw)};
              if (!read_back || *read_back != payload(p, event)) {
                failures[w] = label_of(p) + " read a wrong payload for " + cell.id;
                return;
              }
            }
          } catch (std::exception const& e) {
            failures[w] = e.what();
          }
        });
      }
    }
    for (auto const& failure : failures) {
      CAPTURE(round, failure);
      CHECK(failure.empty());
    }
  }
}

TEST_CASE("storage_reader: concurrent first index lookups agree", "[form]")
{
  // get_index runs under the persistence lock, so only direct storage calls (or list_indices)
  // can build the same index concurrently; whichever build is published, every caller sees it.
  std::string const file_name =
    "storage_concurrent_index_" + form::technology::to_string(technology) + ".root";
  std::string const creator = "concurrent_index";
  std::vector<cell_index> cells;
  for (std::uint64_t event = 0; event != 30; ++event) {
    cells.push_back(make_cell(event, 0));
  }
  write_cells(file_name, creator, cells);
  auto const expected = ids_of(cells);

  std::size_t const threads = 8;
  for (int round = 0; round != 5; ++round) {
    storage_reader reader;
    form::experimental::config::tech_setting_config const settings{};
    std::vector<std::string> failures(threads);
    std::latch start{static_cast<std::ptrdiff_t>(threads)};
    {
      std::vector<std::jthread> workers;
      for (std::size_t w = 0; w != threads; ++w) {
        workers.emplace_back([&, w] {
          start.arrive_and_wait();
          try {
            // Half list the index, half look up each id; both build it on first use.
            if (w % 2 == 0) {
              if (reader.list_indices(index_token_of(file_name, creator), settings) != expected) {
                failures[w] = "list_indices returned a different index";
              }
              return;
            }
            for (std::size_t row = 0; row != expected.size(); ++row) {
              if (reader.get_index(index_token_of(file_name, creator), expected[row], settings) !=
                  row) {
                failures[w] = "get_index returned a wrong row for " + expected[row];
                return;
              }
            }
          } catch (std::exception const& e) {
            failures[w] = e.what();
          }
        });
      }
    }
    for (auto const& failure : failures) {
      CAPTURE(round, failure);
      CHECK(failure.empty());
    }
  }
}

#ifdef USE_RNTUPLE_STORAGE
TEST_CASE("Persistence read: concurrent reads of TTree and RNTuple products in one file", "[form]")
{
  // Payload reads run outside the FORM locks. TTree and RNTuple use separate container locks, so
  // concurrent reads of the two technologies are not serialized by those locks.
  using form::technology::root_rntuple;
  using form::technology::root_ttree;

  std::string const file_name =
    "persistence_concurrent_mixed_" + form::technology::to_string(technology) + ".root";
  std::string const creator = "concurrent_mixed";
  auto const* const type = &typeid(std::vector<int>);
  std::uint64_t const events = 30;
  struct product {
    std::string label;
    form::technology::id tech;
  };
  std::vector<product> const products{{.label = "tree0", .tech = root_ttree},
                                      {.label = "tree1", .tech = root_ttree},
                                      {.label = "tuple0", .tech = root_rntuple},
                                      {.label = "tuple1", .tech = root_rntuple}};
  auto const payload = [](std::size_t p, std::uint64_t event) {
    return std::vector<int>{static_cast<int>(p), static_cast<int>(event)};
  };
  {
    auto writer = create_persistence_writer();
    writer->configure_tech_settings(form::experimental::config::tech_setting_config{});
    std::vector<std::pair<placement, std::type_info const*>> containers;
    containers.reserve(products.size());
    for (auto const& [label, tech] : products) {
      containers.emplace_back(make_placement(file_name, creator, label, tech), type);
    }
    writer->create_containers(containers);
    for (std::uint64_t event = 0; event != events; ++event) {
      std::vector<std::vector<int>> record;
      record.reserve(products.size());
      for (auto const tech : {root_ttree, root_rntuple}) {
        std::optional<placement> committed;
        for (std::size_t p = 0; p != products.size(); ++p) {
          if (products[p].tech != tech) {
            continue;
          }
          auto const place = make_placement(file_name, creator, products[p].label, tech);
          record.push_back(payload(p, event));
          writer->register_write(
            identity(creator, products[p].label), place, &record.back(), *type);
          committed = place;
        }
        if (committed) {
          writer->commit_place(*committed, event_cell(event));
        }
      }
    }
    writer->finalize();
  }

  // Two threads per product, all started together, with fresh readers each round.
  std::size_t const threads = 2 * products.size();
  for (int round = 0; round != 5; ++round) {
    auto const reader = reader_of(file_name);
    std::vector<std::string> failures(threads);
    std::latch start{static_cast<std::ptrdiff_t>(threads)};
    {
      std::vector<std::jthread> workers;
      for (std::size_t w = 0; w != threads; ++w) {
        workers.emplace_back([&, w] {
          auto const p = w % products.size();
          auto const& label = products[p].label;
          start.arrive_and_wait();
          try {
            reader->prime(creator, test_stage, label, *type);
            for (std::uint64_t event = 0; event != events; ++event) {
              void const* raw = nullptr;
              reader->read(creator, test_stage, label, event_cell(event), &raw, *type);
              std::unique_ptr<std::vector<int> const> const read_back{
                static_cast<std::vector<int> const*>(raw)};
              if (!read_back || *read_back != payload(p, event)) {
                failures[w] = label + " read a wrong payload for event " + std::to_string(event);
                return;
              }
            }
          } catch (std::exception const& e) {
            failures[w] = e.what();
          }
        });
      }
    }
    for (auto const& failure : failures) {
      CAPTURE(round, failure);
      CHECK(failure.empty());
    }
  }
}
#endif

#ifdef USE_RNTUPLE_STORAGE
TEST_CASE("Navigation read: a product held by TTree and RNTuple is read from RNTuple", "[form]")
{
  using form::technology::root_rntuple;
  using form::technology::root_ttree;

  std::string const file_name =
    "navigation_read_mixed_" + form::technology::to_string(technology) + ".root";
  auto const* const type = &typeid(std::vector<int>);
  auto const ttree_hits = make_placement(file_name, "tracker", "hits", root_ttree);
  auto const ttree_tracks = make_placement(file_name, "tracker", "tracks", root_ttree);
  auto const rntuple_hits = make_placement(file_name, "tracker", "hits", root_rntuple);
  // Distinct payloads show which technology a read came from.
  std::vector<int> const hits_in_ttree{1};
  std::vector<int> const tracks_in_ttree{2};
  std::vector<int> const hits_in_rntuple{3};
  auto const cell = event_cell(1);
  {
    auto writer = create_persistence_writer();
    writer->configure_tech_settings(form::experimental::config::tech_setting_config{});
    writer->create_containers({{ttree_hits, type}, {ttree_tracks, type}, {rntuple_hits, type}});
    writer->register_write(identity("tracker", "hits"), ttree_hits, &hits_in_ttree, *type);
    writer->register_write(identity("tracker", "tracks"), ttree_tracks, &tracks_in_ttree, *type);
    writer->commit_place(ttree_hits, cell);
    writer->register_write(identity("tracker", "hits"), rntuple_hits, &hits_in_rntuple, *type);
    writer->commit_place(rntuple_hits, cell);
    writer->finalize();
  }

  using Catch::Matchers::ContainsSubstring;
  auto const reader = reader_of(file_name);
  // prime() accepts the file and primes the locations the reads below use.
  CHECK_NOTHROW(reader->prime("tracker", test_stage, "hits", *type));
  CHECK_NOTHROW(reader->prime("tracker", test_stage, "tracks", *type));
  // A configured product the file does not hold is refused at setup, by name.
  CHECK_THROWS_WITH(reader->prime("tracker", test_stage, "showers", *type),
                    ContainsSubstring("holds no product 'showers'"));

  CHECK(read_through_navigation(*reader, identity("tracker", "hits"), cell) == hits_in_rntuple);
  CHECK(read_through_navigation(*reader, identity("tracker", "tracks"), cell) == tracks_in_ttree);

  // The index path cannot choose a technology per product, so only navigation reads this file.
  CHECK_THROWS_WITH(read_through_index(*reader, identity("tracker", "hits"), cell.id),
                    ContainsSubstring("multiple storage technologies"));
}

TEST_CASE("Navigation read: a technology without a readable dictionary does not block another",
          "[form]")
{
  using Catch::Matchers::ContainsSubstring;
  using form::technology::root_rntuple;
  using form::technology::root_ttree;

  std::string const file_name =
    "navigation_read_unused_tech_" + form::technology::to_string(technology) + ".root";
  auto const* const type = &typeid(std::vector<int>);
  // Both technologies are planned, so the descriptor lists both, but only RNTuple is written:
  // the file has no TTree product dictionary.
  auto const ttree_tracks = make_placement(file_name, "tracker", "tracks", root_ttree);
  auto const rntuple_hits = make_placement(file_name, "tracker", "hits", root_rntuple);
  std::vector<int> const hits{7};
  auto const cell = event_cell(1);
  {
    auto writer = create_persistence_writer();
    writer->configure_tech_settings(form::experimental::config::tech_setting_config{});
    writer->create_containers({{ttree_tracks, type}, {rntuple_hits, type}});
    writer->register_write(identity("tracker", "hits"), rntuple_hits, &hits, *type);
    writer->commit_place(rntuple_hits, cell);
    writer->finalize();
  }

  auto const reader = reader_of(file_name);
  CHECK_NOTHROW(reader->prime("tracker", test_stage, "hits", *type));
  CHECK(read_through_navigation(*reader, identity("tracker", "hits"), cell) == hits);

  // A product only the unreadable dictionary could have listed names that dictionary.
  CHECK_THROWS_WITH(reader->prime("tracker", test_stage, "tracks", *type),
                    ContainsSubstring("holds no product 'tracks'") &&
                      ContainsSubstring(navigation_dictionary_name(root_ttree)));
  CHECK_THROWS_WITH(read_through_navigation(*reader, identity("tracker", "tracks"), cell),
                    ContainsSubstring(navigation_dictionary_name(root_ttree)));
}

TEST_CASE("Persistence read: listing names a dictionary it could not read", "[form]")
{
  using form::technology::root_rntuple;
  using form::technology::root_ttree;

  std::string const file_name =
    "persistence_listing_unreadable_" + form::technology::to_string(technology) + ".root";
  auto const* const type = &typeid(std::vector<int>);
  // Both technologies are planned but only RNTuple receives products, so the writer writes no TTree
  // dictionary at all; nothing is corrupted.
  auto const ttree_tracks = make_placement(file_name, "tracker", "tracks", root_ttree);
  auto const rntuple_hits = make_placement(file_name, "tracker", "hits", root_rntuple);
  std::vector<int> const hits{7};
  {
    auto writer = create_persistence_writer();
    writer->configure_tech_settings(form::experimental::config::tech_setting_config{});
    writer->create_containers({{ttree_tracks, type}, {rntuple_hits, type}});
    writer->register_write(identity("tracker", "hits"), rntuple_hits, &hits, *type);
    writer->commit_place(rntuple_hits, event_cell(1));
    writer->finalize();
  }

  auto const contents = reader_of(file_name)->list_products();
  CHECK(contents.products ==
        std::vector{stored_product{.file_name = file_name,
                                   .identity = identity("tracker", "hits"),
                                   .locations = {stored_location{
                                     .technology = root_rntuple,
                                     .hierarchy_key = hierarchy_key(cell_hierarchy{{"event"}})}}}});
  // The TTree dictionary is reported, since the products it would list are unknown.
  REQUIRE(contents.unreadable.size() == 1);
  CHECK(contents.unreadable.front().file_name == file_name);
  CHECK(contents.unreadable.front().technology == root_ttree);
  CHECK_FALSE(contents.unreadable.front().reason.empty());
}

TEST_CASE("Persistence read: listed locations are ordered by technology, then hierarchy key",
          "[form]")
{
  using form::technology::root_rntuple;
  using form::technology::root_ttree;

  std::string const file_name =
    "persistence_listing_locations_" + form::technology::to_string(technology) + ".root";
  auto const* const type = &typeid(std::vector<int>);
  // The dictionary orders these by layer names ([run, z] before [run_a]), but by hierarchy key
  // "run_a" comes before "run_z", so the listing's order is its own.
  cell_index const run_z{.id = "[run:1, z:1]", .hierarchy = {{"run", "z"}}, .layer_values = {1, 1}};
  cell_index const run_a{.id = "[run_a:1]", .hierarchy = {{"run_a"}}, .layer_values = {1}};
  {
    auto writer = create_persistence_writer();
    writer->configure_tech_settings(form::experimental::config::tech_setting_config{});
    auto const ttree_hits = make_placement(file_name, "tracker", "hits", root_ttree);
    auto const rntuple_hits = make_placement(file_name, "tracker", "hits", root_rntuple);
    writer->create_containers({{ttree_hits, type}, {rntuple_hits, type}});
    for (auto const& cell : {run_z, run_a}) {
      auto const payload = payload_of(cell);
      for (auto const& place : {ttree_hits, rntuple_hits}) {
        writer->register_write(identity("tracker", "hits"), place, &payload, *type);
        writer->commit_place(place, cell);
      }
    }
    writer->finalize();
  }

  auto const contents = reader_of(file_name)->list_products();
  REQUIRE(contents.products.size() == 1);
  CHECK(contents.products.front().locations ==
        std::vector<stored_location>{{.technology = root_ttree, .hierarchy_key = "run_a"},
                                     {.technology = root_ttree, .hierarchy_key = "run_z"},
                                     {.technology = root_rntuple, .hierarchy_key = "run_a"},
                                     {.technology = root_rntuple, .hierarchy_key = "run_z"}});
}
#endif

TEST_CASE("persistence_writer: a cell written twice by one stream throws", "[form]")
{
  std::string const file_name =
    "persistence_writer_duplicate_" + form::technology::to_string(technology) + ".root";
  CHECK_THROWS_AS(
    write_cells(file_name, "duplicate_creator", {event_cell(1), event_cell(2), event_cell(1)}),
    std::runtime_error);
}

TEST_CASE("storage_reader get_index: a cell recorded twice in the index throws", "[form]")
{
  std::string const file_name =
    "storage_reader_duplicate_" + form::technology::to_string(technology) + ".root";
  std::string const creator = "duplicate_creator";
  {
    form::experimental::config::tech_setting_config const settings{};
    auto storage = create_storage_writer();
    REQUIRE(storage != nullptr);
    placement const index_place{
      file_name, build_full_label(row_space(creator), "index"), technology};
    storage->create_containers({{index_place, &typeid(std::string)}}, settings);
    for (std::string const id : {"[event:1]", "[event:2]", "[event:1]"}) {
      storage->fill_container(index_place, &id, typeid(std::string));
      storage->commit_containers(index_place);
    }
  }

  // Which row holds [event:1] is ambiguous, so the index is rejected rather than guessed.
  storage_reader reader;
  form::experimental::config::tech_setting_config const settings{};
  CHECK_THROWS_AS(reader.get_index(index_token_of(file_name, creator), "[event:2]", settings),
                  std::runtime_error);
  CHECK_THROWS_AS(reader.list_indices(index_token_of(file_name, creator), settings),
                  std::runtime_error);
}

TEST_CASE("register_write returns a token locating the written product", "[form]")
{
  using namespace form::experimental::config;

  std::string const file_name =
    "registerwrite_rowid_" + form::technology::to_string(technology) + ".root";
  std::string const creator = "rowid_creator";
  std::string const container = build_full_label(row_space(creator), "prod");

  std::vector<int> const first = {11, 22, 33};
  std::vector<int> const second = {44, 55, 66};

  token token_first;
  token token_second;
  {
    auto writer = create_persistence_writer();
    REQUIRE(writer != nullptr);
    writer->configure_tech_settings(tech_setting_config{});
    auto const prod_place = make_placement(file_name, creator, "prod", technology);
    // Persistence adds the place's index container itself; the caller names only the product.
    writer->create_containers({{prod_place, &typeid(std::vector<int>)}});

    token_first = writer->register_write(
      identity(creator, "prod"), prod_place, &first, typeid(std::vector<int>));
    writer->commit_place(prod_place, make_cell(1, 1));

    token_second = writer->register_write(
      identity(creator, "prod"), prod_place, &second, typeid(std::vector<int>));
    writer->commit_place(prod_place, make_cell(1, 2));
  }

  // The returned token carries the placement and the 0-based, monotonically increasing row
  CHECK(token_first.has_id());
  CHECK(token_first.id() == 0u);
  CHECK(token_first.container_name() == container);
  CHECK(token_second.has_id());
  CHECK(token_second.id() == 1u);

  // token returned by the write is directly usable on the read side: no hand-buit token or re-scan
  storage_reader reader;
  tech_setting_config const settings{};

  // read_container allocates the payload and transfers ownership to the caller.
  void const* raw = nullptr;
  reader.read_container(token_first, &raw, typeid(std::vector<int>), settings);
  std::unique_ptr<std::vector<int> const> const got_first(
    static_cast<std::vector<int> const*>(raw));
  REQUIRE(got_first != nullptr);
  CHECK(*got_first == first);

  raw = nullptr;
  reader.read_container(token_second, &raw, typeid(std::vector<int>), settings);
  std::unique_ptr<std::vector<int> const> const got_second(
    static_cast<std::vector<int> const*>(raw));
  REQUIRE(got_second != nullptr);
  CHECK(*got_second == second);
}

TEST_CASE("register_write throws when the backend does not address rows", "[form]")
{
  using namespace form::experimental::config;

  // The generic ("no technology specified") backend's write container is a no-op whose fill()
  // returns invalid_row_id, and its read side is a no-op too, so a product routed there could
  // never be located on read. register_write must reject that rather than return an unusable
  // token whose row would later be used as the read-side navigation key.
  form::technology::id const generic{};
  std::string const file_name = "registerwrite_notset_row.generic";
  std::string const creator = "notset_creator";

  std::vector<int> const payload = {1, 2, 3};

  auto writer = create_persistence_writer();
  REQUIRE(writer != nullptr);
  writer->configure_tech_settings(tech_setting_config{});
  auto const prod_place = make_placement(file_name, creator, "prod", generic);
  writer->create_containers({{prod_place, &typeid(std::vector<int>)}});

  CHECK_THROWS_AS(writer->register_write(
                    identity(creator, "prod"), prod_place, &payload, typeid(std::vector<int>)),
                  std::runtime_error);
}

TEST_CASE("storage_reader get_index: ids not recorded in the index throw", "[form]")
{
  std::string const file_name =
    "storage_reader_index_branches_" + form::technology::to_string(technology) + ".root";
  std::string const creator = "storage_reader_creator";
  write_cells(file_name, creator, {make_cell(1, 2)});

  storage_reader reader;
  auto const index_token = index_token_of(file_name, creator);
  form::experimental::config::tech_setting_config const settings{};

  CHECK(reader.get_index(index_token, "[event:1, segment:2]", settings) == 0);

  // Only the canonical id written for a cell locates it; nothing falls back to row 0.
  for (auto const* id : {"[]",
                         "plain-text-id",
                         "[event:1]",
                         "[event:0, segment:0]",
                         "[event:1,segment:2]",
                         "[segment:2, event:1]",
                         "[EVENT:1, SEGMENT:2]",
                         "[EVENT=1;SEGMENT=2]",
                         "[event:01, segment:2]"}) {
    INFO("id: " << id);
    CHECK_THROWS_AS(reader.get_index(index_token, id, settings), std::runtime_error);
  }
}
TEST_CASE("storage_reader get_index: empty container and tech-table branches", "[form]")
{
  using namespace form::experimental::config;

  storage_reader reader;
  token const index_token{
    "storage_reader_hdf5_get_index.root", "creator/index", form::technology::hdf5};

  tech_setting_config const empty_settings;
  CHECK_THROWS_AS(reader.get_index(index_token, "[event:1, segment:1]", empty_settings),
                  std::runtime_error);

  tech_setting_config tech_only_settings;
  tech_only_settings.file_settings[form::technology::hdf5]["different_file"] = {};
  tech_only_settings.container_settings[form::technology::hdf5]["different_container"] = {};
  CHECK_THROWS_AS(reader.get_index(index_token, "[event:1, segment:1]", tech_only_settings),
                  std::runtime_error);

  std::string const file_name =
    "storage_reader_getindex_attr_" + form::technology::to_string(technology) + ".root";
  std::string const creator = "storage_reader_getindex_attr_creator";
  std::vector<int> payload = {5, 6, 7};
  {
    auto writer = create_persistence_writer();
    REQUIRE(writer != nullptr);
    writer->configure_tech_settings(tech_setting_config{});
    auto const prod_place = make_placement(file_name, creator, "prod", technology);
    // Persistence adds the place's index container itself; the caller names only the product.
    writer->create_containers({{prod_place, &typeid(std::vector<int>)}});
    writer->register_write(
      identity(creator, "prod"), prod_place, &payload, typeid(std::vector<int>));
    writer->commit_place(prod_place, make_cell(5, 6));
  }

  tech_setting_config attr_settings;
  attr_settings.file_settings[technology][file_name] = {{"compression", "1"}};
  CHECK(reader.get_index(
          index_token_of(file_name, creator), "[event:5, segment:6]", attr_settings) == 0);
  CHECK_THROWS_AS(reader.get_index(index_token_of(file_name, creator), "missing-id", attr_settings),
                  std::runtime_error);

  // The index of a (file, container) is read once; later settings do not rebuild it.
  tech_setting_config container_attr_settings;
  container_attr_settings
    .container_settings[technology][build_full_label(row_space(creator), "index")] = {
    {"split", "0"}};
  CHECK(reader.get_index(index_token_of(file_name, creator),
                         "[event:5, segment:6]",
                         container_attr_settings) == 0);
  CHECK_THROWS_AS(
    reader.get_index(index_token_of(file_name, creator), "missing-id", container_attr_settings),
    std::runtime_error);
}

TEST_CASE("storage_reader prime/list_indices/read_container: attribute and error branches",
          "[form]")
{
  using namespace form::experimental::config;

  std::string const file_name =
    "storage_reader_misc_attr_" + form::technology::to_string(technology) + ".root";
  std::string const creator = "storage_reader_misc_creator";
  std::vector<int> payload = {9, 8, 7};
  {
    auto writer = create_persistence_writer();
    REQUIRE(writer != nullptr);
    writer->configure_tech_settings(tech_setting_config{});
    auto const prod_place = make_placement(file_name, creator, "prod", technology);
    // Persistence adds the place's index container itself; the caller names only the product.
    writer->create_containers({{prod_place, &typeid(std::vector<int>)}});
    writer->register_write(
      identity(creator, "prod"), prod_place, &payload, typeid(std::vector<int>));
    writer->commit_place(prod_place, make_cell(9, 8));
  }

  storage_reader reader;
  token const index_token{file_name, build_full_label(row_space(creator), "index"), technology};

  tech_setting_config file_attr_settings;
  file_attr_settings.file_settings[technology][file_name] = {{"compression", "1"}};

  CHECK_NOTHROW(reader.prime(index_token, typeid(std::string), file_attr_settings));

  void const* raw = nullptr;
  CHECK_NOTHROW(reader.read_container(
    token{file_name, build_full_label(row_space(creator), "prod"), technology, 0},
    &raw,
    typeid(std::vector<int>),
    file_attr_settings));

  tech_setting_config const empty_settings;
  CHECK_THROWS_AS(reader.list_indices(
                    token{"storage_reader_hdf5_misc.root", "creator/index", form::technology::hdf5},
                    empty_settings),
                  std::runtime_error);

  tech_setting_config container_attr_settings;
  container_attr_settings
    .container_settings[technology][build_full_label(row_space(creator), "index")] = {
    {"split", "0"}};

  CHECK_NOTHROW(reader.list_indices(index_token, container_attr_settings));
  CHECK_NOTHROW(reader.read_container(
    token{file_name, build_full_label(row_space(creator), "prod"), technology, 0},
    &raw,
    typeid(std::vector<int>),
    container_attr_settings));
}

TEST_CASE("Root branch prime: error paths", "[form]")
{
  SECTION("no file attached throws")
  {
    auto container = create_read_container(technology, "SomeTree/branch");
    CHECK_THROWS_AS(container->prime(typeid(std::vector<int>)), std::runtime_error);
  }

  SECTION("container name not found throws")
  {
    std::vector<int> data = {1};
    form::test::write(technology, data);
    auto file = create_file(technology.major, form::test::test_file_name, 'i');
    auto container = create_read_container(technology, "NonExistentTreeForPrime/branch");
    container->set_file(file);
    CHECK_THROWS_AS(container->prime(typeid(std::vector<int>)), std::runtime_error);
  }

  SECTION("branch not found throws")
  {
    std::vector<int> data = {1};
    form::test::write(technology, data);
    auto file = create_file(technology.major, form::test::test_file_name, 'i');
    auto container = create_read_container(
      technology, std::string(form::test::test_tree_name) + "/NonExistentBranchForPrime");
    container->set_file(file);
    CHECK_THROWS_AS(container->prime(typeid(std::vector<int>)), std::runtime_error);
  }

  SECTION("unsupported type throws")
  {
    struct local_prime_type {};
    std::vector<int> data = {1};
    form::test::write(technology, data);
    auto file = create_file(technology.major, form::test::test_file_name, 'i');
    auto container =
      create_read_container(technology, form::test::make_test_branch_name<std::vector<int>>());
    container->set_file(file);
    CHECK_THROWS_AS(container->prime(typeid(local_prime_type)), std::runtime_error);
  }
}

TEST_CASE("Root branch entries: success and error paths", "[form]")
{
  SECTION("no file attached throws")
  {
    auto container = create_read_container(technology, "SomeTree/branch");
    CHECK_THROWS_AS(container->entries(), std::runtime_error);
  }

  SECTION("tree not found throws")
  {
    std::vector<int> data = {1};
    form::test::write(technology, data);
    auto file = create_file(technology.major, form::test::test_file_name, 'i');
    auto container = create_read_container(technology, "NonExistentTreeForEntries/branch");
    container->set_file(file);
    CHECK_THROWS_AS(container->entries(), std::runtime_error);
  }

  SECTION("branch not found throws")
  {
    std::vector<int> data = {1};
    form::test::write(technology, data);
    auto file = create_file(technology.major, form::test::test_file_name, 'i');
    auto container = create_read_container(
      technology, std::string(form::test::test_tree_name) + "/NonExistentBranchForEntries");
    container->set_file(file);
    CHECK_THROWS_AS(container->entries(), std::runtime_error);
  }

  SECTION("valid container returns entry count")
  {
    std::vector<int> data = {10, 20, 30};
    form::test::write(technology, data);
    auto file = create_file(technology.major, form::test::test_file_name, 'i');
    auto container =
      create_read_container(technology, form::test::make_test_branch_name<std::vector<int>>());
    container->set_file(file);
    CHECK(container->entries() == 1);
  }
}

TEST_CASE("Navigation catalog: built from the dictionary a writer recorded", "[form]")
{
  using namespace form::experimental::config;

  std::string const file_name =
    "navigation_catalog_" + form::technology::to_string(technology) + ".root";
  auto const* const type = &typeid(std::vector<int>);

  struct stream {
    std::string creator;
    std::string stage;
    std::vector<std::string> labels;
    std::vector<cell_index> cells;
  };
  std::vector<stream> const streams{
    {.creator = "tracker",
     .stage = "stage1",
     .labels = {"hits", "tracks"},
     .cells = {make_cell(1, 0), make_cell(1, 1)}},
    {.creator = "tracker", .stage = "stage2", .labels = {"hits"}, .cells = {make_cell(1, 0)}},
    {.creator = "shower",
     .stage = "stage1",
     .labels = {"showers"},
     .cells = {event_cell(1), event_cell(2)}}};

  {
    auto writer = create_persistence_writer();
    writer->configure_tech_settings(tech_setting_config{});
    for (auto const& [creator, stage, labels, cells] : streams) {
      std::vector<std::pair<placement, std::type_info const*>> containers;
      containers.reserve(labels.size());
      for (auto const& label : labels) {
        containers.emplace_back(make_placement(file_name, creator, label, technology, stage), type);
      }
      writer->create_containers(containers);
    }
    for (auto const& [creator, stage, labels, cells] : streams) {
      for (auto const& cell : cells) {
        std::vector<std::vector<int>> record;
        record.reserve(labels.size());
        for (auto const& label : labels) {
          record.push_back(payload_of(cell));
          writer->register_write(identity(creator, label, stage),
                                 make_placement(file_name, creator, label, technology, stage),
                                 &record.back(),
                                 *type);
        }
        writer->commit_place(make_placement(file_name, creator, labels.front(), technology, stage),
                             cell);
      }
    }
    writer->finalize();
  }

  storage_reader storage;
  form::experimental::config::tech_setting_config const settings{};
  auto const catalog = load_navigation_catalog(storage, file_name, {technology}, settings);

  // Every product the writer recorded is found, at the names the writer built for it.
  for (auto const& [creator, stage, labels, cells] : streams) {
    auto const& hierarchy = cells.front().hierarchy;
    for (auto const& label : labels) {
      product_identity const key{.creator = creator, .stage = stage, .label = label};
      CAPTURE(label, creator, stage);
      REQUIRE(catalog.locations(key).size() == 1);
      auto const& location = catalog.select(key, hierarchy);
      CHECK(location.technology == technology);
      CHECK(location.container_name ==
            make_placement(file_name, creator, label, technology, stage).container_name());
      CHECK(location.hierarchy_key == hierarchy_key(hierarchy));
      CHECK(location.navigation_container == navigation_table_name(hierarchy, technology));
      CHECK(location.navigation_column == navigation_row_column(creator, stage));
    }
  }

  // tracks was written only at stage1.
  CHECK_THROWS(catalog.select({.creator = "tracker", .stage = "stage2", .label = "tracks"},
                              streams.front().cells.front().hierarchy));

  // A listed technology without a dictionary does not hide the products of the others, but a
  // product that is not found names it rather than skipping it silently.
  auto const other = technology == form::technology::root_ttree ? form::technology::root_rntuple
                                                                : form::technology::root_ttree;
  auto const partial = load_navigation_catalog(storage, file_name, {technology, other}, settings);
  auto const& [creator, stage, labels, cells] = streams.front();
  CHECK(partial
          .select({.creator = creator, .stage = stage, .label = labels.front()},
                  cells.front().hierarchy)
          .technology == technology);
  CHECK_THROWS_WITH(partial.select({.creator = "tracker", .stage = "stage2", .label = "tracks"},
                                   cells.front().hierarchy),
                    Catch::Matchers::ContainsSubstring(navigation_dictionary_name(other)));
}

TEST_CASE("Navigation catalog: a malformed dictionary is fatal, an absent one is not", "[form]")
{
  using Catch::Matchers::ContainsSubstring;
  std::string const file_name =
    "navigation_catalog_malformed_" + form::technology::to_string(technology) + ".root";
  auto const dictionary = navigation_dictionary_name(technology);
  // A dictionary with its first columns but without "stage" and the columns after it.
  {
    auto writer = create_storage_writer();
    form::experimental::config::tech_setting_config const settings;
    std::vector<placement> places;
    std::vector<std::pair<placement, std::type_info const*>> containers;
    for (auto const column : {dictionary_product_name_column, dictionary_creator_column}) {
      places.emplace_back(file_name, build_full_label(dictionary, column), technology);
      containers.emplace_back(places.back(), &typeid(std::string));
    }
    writer->create_containers(containers, settings);
    std::string const product{"hits"};
    std::string const creator{"tracker"};
    writer->fill_container(places[0], &product, typeid(std::string));
    writer->fill_container(places[1], &creator, typeid(std::string));
    writer->commit_containers(places[0]);
  }

  storage_reader storage;
  form::experimental::config::tech_setting_config const settings{};
  CHECK_THROWS_WITH(load_navigation_catalog(storage, file_name, {technology}, settings),
                    ContainsSubstring(dictionary) && ContainsSubstring("cannot be read"));

  // A technology whose dictionary is absent altogether is recorded, not fatal.
  auto const other = technology == form::technology::root_ttree ? form::technology::root_rntuple
                                                                : form::technology::root_ttree;
  auto const catalog = load_navigation_catalog(storage, file_name, {other}, settings);
  CHECK_THROWS_WITH(catalog.read_locations({.creator = "tracker", .stage = "", .label = "hits"}),
                    ContainsSubstring(navigation_dictionary_name(other)));
}

TEST_CASE("Navigation catalog: one product written for two hierarchies", "[form]")
{
  std::string const file_name =
    "navigation_catalog_hierarchies_" + form::technology::to_string(technology) + ".root";
  auto const place = make_placement(file_name, "tracker", "hits", technology);
  // The same product, alternating between [event] and [event, segment] cells.
  std::vector<cell_index> const cells{
    event_cell(1), make_cell(1, 0), event_cell(2), make_cell(1, 1)};
  {
    auto writer = create_persistence_writer();
    writer->configure_tech_settings(form::experimental::config::tech_setting_config{});
    writer->create_containers({{place, &typeid(std::vector<int>)}});
    for (auto const& cell : cells) {
      auto const payload = payload_of(cell);
      writer->register_write(
        identity("tracker", "hits"), place, &payload, typeid(std::vector<int>));
      writer->commit_place(place, cell);
    }
    writer->finalize();
  }

  storage_reader storage;
  auto const catalog = load_navigation_catalog(
    storage, file_name, {technology}, form::experimental::config::tech_setting_config{});

  // Both hierarchy locations share the payload container but use separate navigation tables.
  product_identity const hits{.creator = "tracker", .stage = test_stage, .label = "hits"};
  CHECK(catalog.locations(hits).size() == 2);
  for (auto const& hierarchy : {cells[0].hierarchy, cells[1].hierarchy}) {
    CAPTURE(hierarchy_key(hierarchy));
    auto const& location = catalog.select(hits, hierarchy);
    CHECK(location.technology == technology);
    CHECK(location.container_name == place.container_name());
    CHECK(location.hierarchy_key == hierarchy_key(hierarchy));
    CHECK(location.navigation_container == navigation_table_name(hierarchy, technology));
    CHECK(location.navigation_column == navigation_row_column("tracker", test_stage));
  }
}

#ifdef USE_RNTUPLE_STORAGE
TEST_CASE("Navigation catalog: a product held by TTree and RNTuple is read from RNTuple", "[form]")
{
  using form::technology::root_rntuple;
  using form::technology::root_ttree;

  std::string const file_name =
    "navigation_catalog_mixed_" + form::technology::to_string(technology) + ".root";
  auto const* const type = &typeid(std::vector<int>);
  auto const ttree_hits = make_placement(file_name, "tracker", "hits", root_ttree);
  auto const ttree_tracks = make_placement(file_name, "tracker", "tracks", root_ttree);
  auto const rntuple_hits = make_placement(file_name, "tracker", "hits", root_rntuple);
  {
    auto writer = create_persistence_writer();
    writer->configure_tech_settings(form::experimental::config::tech_setting_config{});
    writer->create_containers({{ttree_hits, type}, {ttree_tracks, type}, {rntuple_hits, type}});
    auto const cell = event_cell(1);
    auto const payload = payload_of(cell);
    writer->register_write(identity("tracker", "hits"), ttree_hits, &payload, *type);
    writer->register_write(identity("tracker", "tracks"), ttree_tracks, &payload, *type);
    writer->commit_place(ttree_hits, cell);
    writer->register_write(identity("tracker", "hits"), rntuple_hits, &payload, *type);
    writer->commit_place(rntuple_hits, cell);
    writer->finalize();
  }

  // The production path: the descriptor names the technologies, their dictionaries the products.
  storage_reader storage;
  auto const entries = storage.read_descriptor(file_name, form::technology::major::root)
                         .value_or(descriptor_entries{});
  auto const technologies = parse_technologies(
    descriptor_entry(entries, descriptor_technologies_key).value_or(""), file_name);
  CHECK(technologies.size() == 2);
  auto const catalog = load_navigation_catalog(
    storage, file_name, technologies, form::experimental::config::tech_setting_config{});

  cell_hierarchy const events{{"event"}};

  // hits is in both technologies: both are kept, and RNTuple is the one to read.
  product_identity const hits{.creator = "tracker", .stage = test_stage, .label = "hits"};
  CHECK(catalog.locations(hits).size() == 2);
  CHECK(catalog.select(hits, events).technology == root_rntuple);
  CHECK(catalog.select(hits, events).container_name == rntuple_hits.container_name());

  // tracks is only in TTree, so TTree is read whatever the preference.
  product_identity const tracks{.creator = "tracker", .stage = test_stage, .label = "tracks"};
  CHECK(catalog.select(tracks, events).technology == root_ttree);
  CHECK(catalog.select(tracks, events).container_name == ttree_tracks.container_name());
}
#endif

TEST_CASE("Stage round-trip: a reader locates a product by creator and stage", "[form]")
{
  using namespace form::experimental::config;

  std::string const file_name =
    "stage_roundtrip_" + form::technology::to_string(technology) + ".root";
  auto const* const type = &typeid(std::vector<int>);

  struct stream {
    std::string creator;
    std::string stage;
    std::vector<std::string> labels;
  };

  std::vector<stream> const streams{
    {.creator = "tracker", .stage = "stage1", .labels = {"hits", "tracks"}},
    {.creator = "tracker", .stage = "stage2", .labels = {"hits", "vertices"}},
    {.creator = "tracker", .stage = "", .labels = {"hits"}},
    {.creator = "shower", .stage = "stage1", .labels = {"showers"}}};
  // Events each stream writes.
  std::vector<std::vector<std::uint64_t>> const events{{1, 2, 3}, {2, 3}, {1}, {1}};

  auto const payload = [](std::size_t stream, std::size_t product, std::uint64_t event) {
    return std::vector<int>{
      static_cast<int>(stream), static_cast<int>(product), static_cast<int>(event)};
  };

  {
    auto writer = create_persistence_writer();
    writer->configure_tech_settings(tech_setting_config{});
    for (auto const& [creator, stage, labels] : streams) {
      std::vector<std::pair<placement, std::type_info const*>> containers;
      containers.reserve(labels.size());
      for (auto const& label : labels) {
        containers.emplace_back(make_placement(file_name, creator, label, technology, stage), type);
      }
      writer->create_containers(containers);
    }
    for (std::size_t s = 0; s != streams.size(); ++s) {
      auto const& [creator, stage, labels] = streams[s];
      for (auto const event : events[s]) {
        std::vector<std::vector<int>> record;
        record.reserve(labels.size());
        for (std::size_t p = 0; p != labels.size(); ++p) {
          record.push_back(payload(s, p, event));
          writer->register_write(identity(creator, labels[p], stage),
                                 make_placement(file_name, creator, labels[p], technology, stage),
                                 &record.back(),
                                 *type);
        }
        writer->commit_place(make_placement(file_name, creator, labels.front(), technology, stage),
                             make_cell(event, 0));
      }
    }
    writer->finalize();
  }

  auto reader = create_persistence_reader();
  reader->configure({file_name});
  reader->configure_tech_settings(tech_setting_config{});

  for (std::size_t s = 0; s != streams.size(); ++s) {
    auto const& [creator, stage, labels] = streams[s];
    for (std::size_t p = 0; p != labels.size(); ++p) {
      CHECK(reader->list_indices(creator, stage, labels[p]).size() == events[s].size());
      for (auto const event : events[s]) {
        void const* raw = nullptr;
        reader->read(creator, stage, labels[p], make_cell(event, 0).id, &raw, *type);
        std::unique_ptr<std::vector<int> const> const read_back{
          static_cast<std::vector<int> const*>(raw)};
        REQUIRE(read_back != nullptr);
        CHECK(*read_back == payload(s, p, event));
      }
    }
  }

  // Writer and reader use technology__creator__stage for physical row-space names.
  std::string const tech{form::technology::on_disk_token(technology)};
  storage_reader storage;
  tech_setting_config const settings{};
  auto const index_rows = [&](std::string const& container) {
    return storage.list_indices(token{file_name, container, technology}, settings).size();
  };
  CHECK(index_rows(tech + "__tracker__stage1/index") == 3);
  CHECK(index_rows(tech + "__tracker__stage2/index") == 2);
  CHECK(index_rows(tech + "__tracker__/index") == 1);
  CHECK(index_rows(tech + "__shower__stage1/index") == 1);
  // An empty stage does not fall back to the pre-stage "creator/label" layout.
  CHECK_THROWS(index_rows("tracker/index"));

  form::test::checker checks;
  form::test::column_reader columns{file_name, technology};
  auto const layout =
    form::test::discover(checks, columns, form::technology::to_string(technology));
  form::test::check_layout(checks, columns, layout);
  CHECK(checks.failures() == 0);

  auto const table = layout.table(
    "nav_" + std::string{form::technology::on_disk_token(technology)} + "_cells_event_segment");
  CHECK(table.transform(&form::test::navigation_table::stream_ids) ==
        std::vector<std::pair<std::string, std::string>>{
          {"shower", "stage1"}, {"tracker", ""}, {"tracker", "stage1"}, {"tracker", "stage2"}});
  auto const unstaged = layout.product("hits", "");
  CHECK(unstaged.transform([](auto const& entry) { return entry.container_name; }) ==
        tech + "__tracker__/hits");
  CHECK(unstaged.transform([](auto const& entry) { return entry.navigation_column; }) ==
        "tracker___row");
}

namespace {
  //Intentionally missing a ROOT dictionary
  class class_with_no_dict {
  public:
    class_with_no_dict(int my_int) : my_int_(my_int) {}
    class_with_no_dict() : my_int_(42) {}

    int get_my_int() const { return my_int_; }

  private:
    int my_int_;
  };
}

//Data product without a dictionary is rejected
TEST_CASE("Missing Dictionary")
{
  class_with_no_dict my_obj(43);

  CHECK_THROWS_AS(form::test::write(technology, my_obj), std::runtime_error);
}

//vector<data_product> is rejected when data_product does not have a dictionary.
//This is handled by a different function call path in ROOT.
TEST_CASE("Missing Vector Dictionary")
{
  std::vector<class_with_no_dict> my_vec(1, {44});

  CHECK_THROWS_AS(form::test::write(technology, my_vec), std::runtime_error);
  CHECK_THROWS_AS(form::test::read<std::vector<class_with_no_dict>>(technology),
                  std::runtime_error);
}
