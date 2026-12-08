# WindCrafter HD — Mission 04: Operation Pocket Dimension

## Scope

This experimental iOS build embeds Horizon's actual Rust gameplay runtime and WindCrafter bridge in
the existing WWHD iOS host application. It uses Horizon's integrated server and process-local
control queue; Horizon opens no second window. WWHD remains authoritative for Link, the camera,
combat, quests, rendering, and campaign saves. Horizon owns its Minecraft world and persistence.

The Apple workflow builds reusable ARM64 iPhoneOS code with Xcode 27 and the genuine Apple SDK, but
does not receive private WWHD game files or prepared Minecraft resources. The private local IPA
assembly links the existing Guest.framework, indexes the external game resources, and can add the
locally prepared Horizon resource directory to the app bundle. Existing `Documents/game` import and
validation remain in place. The two runtime save roots are separate, so existing Zelda saves retain
their current location and format.

## Touch controls

The iPhone/iPad touch overlay keeps the normal Zelda controls and adds an accessible Minecraft mode
toggle plus place, break, previous-slot, and next-slot controls. They are hidden until block mode is
enabled. Multi-touch lets Link move while another finger builds. Turning the mode off restores the
unmodified Zelda button path.

## Build and test record

This mission is in progress. The workflow source preparation is pinned to Horizon
`cd2fbebaac98c43dcaa9492e139bc787617895ff` plus the source-only patch in
[`tools/horizon/horizon-windcrafter.patch`](../tools/horizon/horizon-windcrafter.patch). It contains no
game data or prepared runtime resources. The Apple workflow's optional
`build_windcrafter_horizon_bridge` dispatch input compiles Horizon for `aarch64-apple-ios`, checks
for GLES/OpenGL dependencies, and links the bridge into its game-free WWHD host artifact.

The private packager takes `--horizon-resources-root /path/to/horizon-resources` to add the prepared
Minecraft 26.3 resources to the IPA. Without that option, users can place the same folder at
`Documents/WindCrafter/Horizon/resources`. Wind Waker's extracted files remain external at
`Documents/game` and are validated against the app's private index. The test build grants 64 grass
blocks through Horizon's normal `give` handler on first Link pose so placement is immediately testable.

Combined iOS rendering, touch gameplay, Horizon save creation on device, and native WWHD collision
have not yet been physically tested. This is an experimental device-testing build.
