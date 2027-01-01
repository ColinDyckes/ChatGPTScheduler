# SQLite 3.55.0
Official unchanged upstream amalgamation archive downloaded from https://www.sqlite.org/2026/sqlite-amalgamation-3550000.zip.

- Public-domain SQLite source; copyright/public-domain declarations are included in the archive.
- Upstream advertised size: 3,076,745 bytes.
- Verified upstream SHA3-256: `d1ae05ff834bde94ce8d795034d3727ea12fae09711b96703539ba580b824214`
- SHA-256 checked by MSBuild: `c3408626159420e3096ff78825648787eb92e3e1250ecbae1ea096cfeb1fd782`

MSBuild extracts the archive into the build's intermediate directory, compiling only sqlite3.c and including sqlite3.h. No download or separate SQLite runtime is required. Loadable extension support is omitted; thread safety is enabled. No modified upstream files.
