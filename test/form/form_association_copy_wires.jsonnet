// Write the input wires directly, without an algorithm producing a replacement product.
local job = import 'form_association_read_split.jsonnet';

job {
  modules+: {
    output: {
      cpp: 'form_module',
      output_file: 'association_copied_wires.root',
      products: ['wires'],
    },
  },
}
