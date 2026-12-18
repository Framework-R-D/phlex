// A declared wire side fails graph construction; the association file does not list wires.
local job = import 'form_association_read_hits.jsonnet';

job {
  modules+: {
    checker+: { mode: 'check_wires_missing' },
  },
}
