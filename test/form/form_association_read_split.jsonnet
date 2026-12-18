// A second source supplies the wires that are not in the association file.
local job = import 'form_association_read_hits.jsonnet';

job {
  sources+: {
    wires: {
      cpp: 'form_source',
      module_label: 'wires_only',
      stage: 'test',
      input_file: 'association_wires.root',
      products: ['wires'],
    },
  },
  modules+: {
    checker+: { mode: 'check_resolved' },
  },
}
