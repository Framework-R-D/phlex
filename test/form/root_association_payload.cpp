#include <TFile.h>
#include <TTree.h>
#include <TTreeReader.h>
#include <TTreeReaderValue.h>

#include <algorithm>
#include <iostream>
#include <vector>

int main(int argc, char const* const* argv)
{
  if (argc != 2) {
    std::cerr << "usage: root-association-payload <association_job.root>\n";
    return 2;
  }

  TFile file{argv[1], "READ"};
  if (file.IsZombie()) {
    std::cerr << "Could not open " << argv[1] << '\n';
    return 1;
  }

  // Use the fixture's on-disk names directly, without FORM's dictionary or naming helpers.
  auto* tree = file.Get<TTree>("root_ttree__hit_finder:find_hits__test");
  if (not tree or not tree->GetBranch("wire_hits_data")) {
    std::cerr << "Missing the association TTree or its wire_hits_data branch\n";
    return 1;
  }

  TTreeReader reader{tree};
  TTreeReaderValue<std::vector<double>> weights{reader, "wire_hits_data"};
  std::vector<std::vector<double>> rows;
  while (reader.Next()) {
    auto const* row = weights.Get();
    if (not row) {
      std::cerr << "Could not read wire_hits_data at entry " << reader.GetCurrentEntry() << '\n';
      return 1;
    }
    rows.push_back(*row);
  }

  // Parallel spill processing need not write rows in spill order.
  std::ranges::sort(rows);
  std::vector<std::vector<double>> const expected{
    {}, {0.25}, {0.25, 0.25, 0.50}, {0.25, 0.25, 0.50}};
  if (reader.GetEntryStatus() != TTreeReader::kEntryBeyondEnd or rows != expected) {
    std::cerr << "Expected four payload rows (including one empty row) with seven weights; read "
              << rows.size() << " rows (ROOT entry status " << reader.GetEntryStatus() << ")\n";
    return 1;
  }

  std::cout << "ROOT alone read all seven weights in four payload rows\n";
}
