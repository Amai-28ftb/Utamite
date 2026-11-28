# third_party

Utamite.mod2 に組み込んでいるライブラリです。どれも元のファイルを変えずに置いています。
ライセンスは各ライブラリのものです（Utamite の MIT ではありません）。
著作権表示とライセンス文の全文は、ルートの `THIRD_PARTY_NOTICES.txt` にあります。

| ファイル | ライブラリ | ライセンス | ライセンス文の場所 |
|---|---|---|---|
| `json.hpp` | [nlohmann/json](https://github.com/nlohmann/json) 3.11.3 | MIT | `THIRD_PARTY_NOTICES.txt`（ファイルの先頭に SPDX 表記） |
| `pugixml/` | [pugixml](https://pugixml.org) 1.14 | MIT | `pugixml/pugixml.hpp` の末尾 |
| `miniz/` | [miniz](https://github.com/richgel999/miniz) 3.0.2 | MIT | `miniz/LICENSE` |
| `ryml_all.hpp` | [rapidyaml](https://github.com/biojppm/rapidyaml) 0.7.2（c4core を含む） | MIT | ファイルの中（各部分の先頭） |

`ryml_all.hpp` には、c4core が同梱している次のコードも入っています。

- debugbreak（BSD 2-Clause License）
- fast_float（MIT License）
- rng.hpp（MIT License）
- clang の libc++ からコピーされた integer_sequence（MIT License）
- sg14 inplace_function（Boost Software License 1.0）
