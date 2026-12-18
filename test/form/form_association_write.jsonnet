// Writes hits and the wire-to-hit association, but not the wires the association refers to.
{
  stage: 'test',
  driver: {
    cpp: 'generate_layers',
    layers: {
      spill: { parent: 'job', total: 4, starting_number: 0 },
    },
  },
  sources: {
    wires: { cpp: 'association_example' },
  },
  modules: {
    hit_finder: { cpp: 'association_example' },
    output: {
      cpp: 'form_module',
      outputs: {
        hits: { output_file: 'association_job.root', products: ['hits', 'wire_hits'] },
        wires: { output_file: 'association_wires.root', products: ['wires'] },
      },
    },
  },
}
