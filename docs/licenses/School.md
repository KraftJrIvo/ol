# School world artwork and layouts

The importer sizes each texture chart from the metres covered by its UVs before packing the atlas. Room surfaces and alpha-cutout sprites target 16 texels per metre. The original sprite coordinates remain available for saved paint.

The five OL areas use the maps and artwork from the [School C++ project at revision 9a927a7](https://github.com/KraftJrIvo/school-cpp/tree/9a927a7f171d8989519a6e0b28caec1f46213bdb).

| Source directory | OL area |
| --- | --- |
| `ultimatetest1` | Flat 207 |
| `hub` | Dream Hub |
| `again` | The Well |
| `yn` | White Room |
| `isle` | Isle |

Run `python tools/school/import_worlds.py --help` for the importer arguments. It reads the TLW maps and sprite sheets, builds the room meshes and collision geometry, and packs the textures in `res/school`. Building or playing OL needs only the files in the OL release.
