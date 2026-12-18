// A separate job emits the same wire values under the same logical product identity.
local job = import 'form_association_write.jsonnet';

job {
  modules+: {
    output: {
      cpp: 'form_module',
      output_file: 'association_foreign_wires.root',
      products: ['wires'],
    },
  },
}
