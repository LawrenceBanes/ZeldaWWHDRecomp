# Horizon bridge source pin

`horizon-windcrafter.patch` adapts the open-source Horizon checkout to expose its real gameplay session through an in-process native bridge. The base checkout is pinned to `Kelly-Inc/horizon-ios` revision `cd2fbebaac98c43dcaa9492e139bc787617895ff` (`ios-build-118.1`).

The patch contains source changes only. It does not contain Minecraft data, player profiles, private builds, or compiled game resources. `prepare_source.py` fetches the exact base revision and applies the patch into an empty destination; both local Linux builds and the Xcode 27 workflow use that same pin.

The bridge target disables Horizon's default GLES feature. Its renderer dependency graph retains Metal and Vulkan. On iOS, WWHD embeds Horizon headlessly in its existing application lifecycle and continues to use WWHD's Metal renderer for the host presentation.
