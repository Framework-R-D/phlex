// The targets of the resolved association do not state their types, so the source cannot read
// them from the file.
local job = import 'form_association_read_all.jsonnet';

job {
  modules+: {
    checker+: { mode: 'check_untyped_targets' },
  },
}
