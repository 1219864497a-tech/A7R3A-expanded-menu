# `.toolchain/` — 随包的 Python 依赖（Windows x64）

`build.ps1`、`host/*.py`、`tools/*.py` 直接用这里面的包，**不用 pip install**
（`requirements.txt` 只是同一批依赖的清单，方便在别的机器上装一套）。
解释器仍需自己装：Python 3.8+ 64 位（3.11 / 3.12 实测可用）。

| 包 | 版本 | 用途 |
|---|---|---|
| `pyusb` | 1.3.1 | libusb 后端，USB Service Mode |
| `libusb_package` | 1.0.30.1 | 随包的 `libusb-1.0.dll` |
| `pycryptodome` (`Crypto`) | 4.7.0 | PMCA / Senser 的 AES、SHA |
| `cryptography` | 51.0.0 | 证书与密钥解析 |
| `cffi` + `pycparser` | 2.1.1 / 2.x | `cryptography` 的运行时依赖 |
| `importlib_resources` | 3.12 | `cryptography` 的运行时依赖 |
| `keystone` (`keystone_engine`) | 0.9.2 | 补丁汇编（`keystone.dll`） |

## 维护说明

为压缩仓库体积，已从上游发行包里删掉**只用于第三方自测**的目录：

- `Crypto/SelfTest/`（pycryptodome 自测，244 文件 / 4.6 MB）
- `importlib_resources/tests/`

这两个目录不会被 `host/`、`tools/`、`build.ps1` 里的任何代码 import。
要跑第三方自测时，按 `requirements.txt` 用 pip 重新装一套即可。
