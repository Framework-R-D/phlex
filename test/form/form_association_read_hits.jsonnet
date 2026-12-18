// The hit side resolves even when no configured input supplies wires.
local job = import 'form_association_read_unresolved.jsonnet';

job {
  sources+: {
    from_file+: { products: ['wire_hits', 'hits'] },
  },
  modules+: {
    checker+: { mode: 'check_hits' },
  },
}
