#include <TFile.h>
#include <TTree.h>
#include <TTreeReader.h>
#include <TTreeReaderValue.h>

#ifdef PHLEX_TEST_RNTUPLE
#include <ROOT/RNTupleReader.hxx>
#endif

#include <algorithm>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {
  using rows_t = std::vector<std::vector<double>>;

  // Use the fixture's on-disk names directly, without FORM's dictionary or naming helpers.
  rows_t read_tree(char const* path)
  {
    TFile file{path, "READ"};
    if (file.IsZombie()) {
      throw std::runtime_error{"Could not open input file"};
    }
    auto* tree = file.Get<TTree>("root_ttree__hit_finder:find_hits__test");
    if (not tree or not tree->GetBranch("wire_hits_data")) {
      throw std::runtime_error{"Missing the association TTree or its wire_hits_data branch"};
    }

    TTreeReader reader{tree};
    TTreeReaderValue<std::vector<double>> weights{reader, "wire_hits_data"};
    rows_t rows;
    while (reader.Next()) {
      auto const* row = weights.Get();
      if (not row) {
        throw std::runtime_error{"Could not read the wire_hits_data branch"};
      }
      rows.push_back(*row);
    }

    if (reader.GetEntryStatus() != TTreeReader::kEntryBeyondEnd) {
      throw std::runtime_error{"TTree read stopped before the end"};
    }
    return rows;
  }

  rows_t read_rntuple(char const* path)
  {
#ifdef PHLEX_TEST_RNTUPLE
    auto reader = ROOT::RNTupleReader::Open("root_rntuple__hit_finder:find_hits__test", path);
    auto view = reader->GetView<std::vector<double>>("wire_hits_data");
    rows_t rows;
    for (auto const entry : *reader) {
      rows.push_back(view(entry));
    }
    return rows;
#else
    static_cast<void>(path);
    throw std::runtime_error{"RNTuple support not compiled in"};
#endif
  }
}

int main(int argc, char const* const* argv)
{
  if (argc != 2 and (argc != 3 or std::string_view{argv[2]} != "rntuple")) {
    std::cerr << "usage: root-association-payload <association_job.root> [rntuple]\n";
    return 2;
  }

  try {
    auto rows = argc == 3 ? read_rntuple(argv[1]) : read_tree(argv[1]);
    // Parallel spill processing need not write rows in spill order.
    std::ranges::sort(rows);
    rows_t const expected{{}, {0.25}, {0.25, 0.25, 0.50}, {0.25, 0.25, 0.50}};
    if (rows != expected) {
      std::cerr << "Expected four payload rows (including one empty row) with seven weights; read "
                << rows.size() << " rows\n";
      return 1;
    }

    std::cout << "ROOT alone read all seven weights in four payload rows\n";
  } catch (std::exception const& error) {
    std::cerr << argv[1] << ": " << error.what() << '\n';
    return 1;
  }
}
