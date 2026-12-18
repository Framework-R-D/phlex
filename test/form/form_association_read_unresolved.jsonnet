// Reads the association from the file that does not hold the wires. The payload and the
// identities of both sides are readable although the links to the wires cannot be followed.
local job = import 'form_association_read_all.jsonnet';

job {
  sources+: {
    from_file+: {
      input_file: 'association_job.root',
      products: ['wire_hits'],
    },
  },
  modules+: {
    checker+: { mode: 'check_unresolved' },
  },
}
