# DanteRebellionSDTSwap

SKSE plugin (Skyrim SE/AE, built with CommonLibSSE-NG). While Dante's Sin Devil Trigger is active, the model of
Rebellion (Rebellion_4K_BySLN.esp 0xD63 and first-person 0xD62) is swapped in memory to `meshes\DanteChaos\Weapon.nif`
(Devil Sword Dante); it goes back when SDT ends. Separate DLL/ini/log from BonoYamatoSDTSwap, so Vergil's Yamato swap is untouched.

UNTESTED. The code is BonoYamatoSDTSwap's, changed to detect SDT by (a) the SDT effect `OmecaOneDanteSDT.esp|0x838` on the
player or (b) any `SDTArmor=` armour worn. `common/Support.h` is a small re-implementation of the helpers the original used.

## Build (GitHub, no PC tools needed)
1. New repo, upload everything in this folder (including `.github/workflows/build.yml`).
2. Actions tab -> "Build DLLs" -> Run workflow (it also runs on every push).
3. When green, download the artifact `DanteRebellionSDTSwap` -> `SKSE/Plugins/DanteRebellionSDTSwap.dll`.
4. If it fails, copy the red error lines from the Build step and send them to me.

## Install (MO2 mod)
    SKSE/Plugins/DanteRebellionSDTSwap.dll
    SKSE/Plugins/DanteRebellionSDTSwap.ini   (from mod/SKSE/Plugins/)
Keep BonoYamatoSDTSwap.dll/.ini for Vergil. Set LogEnabled=1 (default) and send DanteRebellionSDTSwap.log if the model doesn't change.
