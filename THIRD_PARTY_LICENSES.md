# Third-Party Licenses & Redistributables

To make installation effortless for blind and low-vision players, the release archive and [`redist/x86/`](redist/x86/) include the following 32-bit (`x86`) screen-reader client libraries:

---

## 1. Tolk (`Tolk.dll`, `SAAPI32.dll`, `dolapi32.dll`)
- **Author:** Davy Kager (`<mail@davykager.nl>`)
- **Upstream Source:** <https://github.com/dkager/tolk>
- **License:** GNU Lesser General Public License v3.0 (LGPL-3.0)
- **Notes:**
  - `Tolk.dll` (`x86`) is built from official `dkager/tolk` source with minimal STL-free CRT glue so it requires no external Visual C++ Redistributable DLLs.
  - `SAAPI32.dll` (System Access client API) and `dolapi32.dll` (Dolphin SuperNova client API) are included verbatim from `dkager/tolk/libs/x86/`.
  - Under the LGPLv3, users may replace `Tolk.dll` with any compatible 32-bit (`x86`) build of Tolk at any time.

---

## 2. NVDA Controller Client (`nvdaControllerClient32.dll`)
- **Author:** NV Access Limited & NVDA Contributors
- **Upstream Source:** <https://github.com/nvaccess/nvda>
- **License:** GNU Lesser General Public License v2.1 (LGPL-2.1)
- **Notes:**
  - Included verbatim from `dkager/tolk/libs/x86/nvdaControllerClient32.dll` (standard 32-bit NVDA Controller Client library).
  - Under the LGPLv2.1, users may replace `nvdaControllerClient32.dll` with any compatible 32-bit (`x86`) build from NV Access at any time.
