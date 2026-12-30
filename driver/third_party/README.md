# Third-party sources

## `libadrenotools` (and `lib/linkernsbypass`)

- **Upstream**: https://github.com/bylaws/libadrenotools (`8fae8ce254dfc1344527e05301e43f37dea2df80`)
- **Submodule vendored**: https://github.com/bylaws/liblinkernsbypass (`aa3975893d83ef1bc84c321ec60c65fbf1287887`)
- **License**: BSD 2-Clause License (GPLv3-compatible; see [`libadrenotools/LICENSE`](libadrenotools/LICENSE) and [`libadrenotools/lib/linkernsbypass/LICENSE`](libadrenotools/lib/linkernsbypass/LICENSE))
- **Purpose**: Loads user-supplied custom Vulkan drivers (such as Mesa Turnip for Adreno GPUs) on Android without root.
- **Note**: Vendored directly (nested `.git` metadata removed) so standard checkouts and CI builds work without recursive submodule fetching.
