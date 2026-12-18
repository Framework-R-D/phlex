// Writes the wires as well, so that a reading job can follow both sides of the association.
local job = import 'form_association_write.jsonnet';

job {
  modules+: {
    output: {
      cpp: 'form_module',
      output_file: 'association_all.root',
      products: ['wires', 'hits', 'wire_hits'],
    },
  },
}
