# PawnIO modules

Three modules from [PawnIO.Modules 0.2.12](https://github.com/namazso/PawnIO.Modules/releases/tag/0.2.12),
copied without changes from `release_0_2_12.zip`. The PawnIO driver runs only modules signed by its
makers, so these cannot be rebuilt here. chipu carries them as resources and passes them to the driver.

| File | Used for | SHA-256 |
|---|---|---|
| `IntelMSR.bin` | Core voltage on Intel | `30a5a302283de1e080dfee99e686eca91d7e53e911095cb91a320fb961f1ce12` |
| `IntelMCHBAR.bin` | Memory timings on Intel | `3f82b832d99b4aac37d2a20fdb7c9baa2a3bc0488612c9019c9484eb0e8a6eae` |
| `AMDFamily17.bin` | Both on AMD Zen | `dae74615761b78bdf064dfb3e136252ddcc6fc727d88f14738d0e5800d427a91` |

They are under the GNU LGPL 2.1, in [COPYING](COPYING). Their source is in the
[PawnIO.Modules repository](https://github.com/namazso/PawnIO.Modules/tree/0.2.12). To use another
version, replace the files and build chipu again.

The driver itself is not in this repository. It comes from [pawnio.eu](https://pawnio.eu).
