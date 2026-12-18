# FORM (Fine-grained Object Reading/Writing Model)

Prototype development for I/O infrastructure supporting Phlex

## build

`cmake -DUSE_FORM_ALONE=ON -DFORM_USE_ROOT_STORAGE=ON ../phlex/ ; make`

## run writer

`./test/form/phlex_writer ; ls -l toy.root`

## ROOT checks

```cpp
TFile* file =  TFile::Open("toy.root")
file->ls()
TTree* tree1 = (TTree*)file->Get("<ToyAlg_Segment>");
tree1->Print()
TTree* tree2 = (TTree*)file->Get("<ToyAlg_Event>");
tree2->Print()
tree1->Scan()
tree2->Scan()
```

## run reader

`./test/form/phlex_reader`

## Experimental association compatibility

The FORM file descriptor and the association target description have independent versions.
The descriptor's `form_layout_version` (`0.1`) governs file navigation, while the first string in the association's `<suffix>_targets` column identifies how to interpret its target metadata.
The prototype writes `phlex-association/2`, which records each side's producing-job origin and collection size along with its product identity and data cell.
The association reader rejects other target-layout versions, including the unpublished `phlex-association/1`; there is no migration path for those files.

The association layout tag does not version the C++ payload type.
For a payload-bearing association, register the stored `association<L, R, D>` type so FORM requests the `<suffix>_data` column as `std::vector<D>`.
FORM does not migrate the association when `D` changes or when a payload is added or removed.
To change the payload representation, regenerate the association with the new type or read it with its original type and explicitly produce a replacement association.

Before 1.0, file compatibility checks for this prototype are comparisons with `upstream/main`, not a guarantee for older releases.
The prototype at `59d706cd` and `main` at `8932704ea25288ef8531826aa167442b01c20edd` read each other's ordinary vector fixtures on TTree and RNTuple.
That check does not establish cross-version reads for association products, and descriptorless Phlex/FORM `0.4.3` files are outside its scope.
