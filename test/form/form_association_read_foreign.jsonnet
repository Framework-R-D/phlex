local job = import 'form_association_read_split.jsonnet';

job {
  // The first spill has no pairs and therefore no target to check.
  driver+: {
    layers+: {
      spill+: { total: 1, starting_number: 1 },
    },
  },
  sources+: {
    wires+: { input_file: 'association_foreign_wires.root' },
  },
}
