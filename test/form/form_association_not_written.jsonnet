// The association cannot be represented in a file, but only the hits are written.
local job = import 'form_association_write_whole_product.jsonnet';

job {
  modules+: {
    output: {
      cpp: 'form_module',
      output_file: 'association_not_written.root',
      products: ['hits'],
    },
  },
}
