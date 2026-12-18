local job = import 'form_association_read_split.jsonnet';

job {
  sources+: {
    wires+: { input_file: 'association_copied_wires.root' },
  },
}
