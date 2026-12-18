// The association relates whole products, which the file layout cannot represent.
local job = import 'form_association_write.jsonnet';

job {
  modules+: {
    hit_finder+: { mode: 'whole_wires' },
  },
}
