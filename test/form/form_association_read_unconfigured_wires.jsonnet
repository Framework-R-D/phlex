// Unlike the split file, the complete file lists wires even though the source does not serve them.
local job = import 'form_association_read_missing_wires.jsonnet';

job {
  sources+: {
    from_file+: { input_file: 'association_all.root' },
  },
}
