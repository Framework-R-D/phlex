// Reads the wires, the hits and the association in a fresh process and follows both sides.
// No creator is configured: each product keeps the creator the file records for it, which is
// what the association's references name.
{
  // A later stage than the one that wrote the file; the products keep their stage, 'test'.
  stage: 'check',
  driver: {
    cpp: 'generate_layers',
    layers: {
      spill: { parent: 'job', total: 4, starting_number: 0 },
    },
  },
  sources: {
    from_file: {
      cpp: 'form_source',
      stage: 'test',
      input_file: 'association_all.root',
      products: ['wires', 'hits', 'wire_hits'],
    },
  },
  modules: {
    checker: { cpp: 'association_example', mode: 'check_resolved' },
  },
}
