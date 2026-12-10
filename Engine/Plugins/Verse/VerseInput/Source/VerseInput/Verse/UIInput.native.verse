# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
using { /Verse.org/Assets }
using { /Verse.org/Native }
using { /Verse.org/Simulation }

@available{MinUploadedAtFNVersion := 4000}
Input<public> := module:
    @doc("The module contains a set of Input Actions that are available in UI mode, given that they're bound to an interactive UI element.")
    @available{MinUploadedAtFNVersion := 4000}
    UI<public> := module:
        @doc("MenuNavigationMapping includes the following actions with default key bindings:\n{
        }  * NextTab: E/Gamepad Right Shoulder\n{
        }  * PreviousTab: Q/Gamepad Left Shoulder\n{
        }  * NextPage: C/Gamepad Right Trigger\n{
        }  * PreviousPage: Z/Gamepad Left Trigger\n{
        }  * Back: Escape/Gamepad Back Button")
        @available{MinUploadedAtFNVersion := 4000}
        MenuNavigationMapping<public>:input_mapping = MakeAsset(input_mapping, "/Game/Input/EnhancedInput/UI/MenuNavigation/IMC_UI_MenuNavigation.IMC_UI_MenuNavigation")

        @available{MinUploadedAtFNVersion := 4000}
        NextTab<public>:input_action(logic) = MakeAsset(input_action(logic), "/Game/Input/EnhancedInput/UI/MenuNavigation/IA_UI_NextTab.IA_UI_NextTab")

        @available{MinUploadedAtFNVersion := 4000}
        PreviousTab<public>:input_action(logic) = MakeAsset(input_action(logic), "/Game/Input/EnhancedInput/UI/MenuNavigation/IA_UI_PreviousTab.IA_UI_PreviousTab")

        @available{MinUploadedAtFNVersion := 4000}
        NextPage<public>:input_action(logic) = MakeAsset(input_action(logic), "/Game/Input/EnhancedInput/UI/MenuNavigation/IA_UI_NextPage.IA_UI_NextPage")

        @available{MinUploadedAtFNVersion := 4000}
        PreviousPage<public>:input_action(logic) = MakeAsset(input_action(logic), "/Game/Input/EnhancedInput/UI/MenuNavigation/IA_UI_PreviousPage.IA_UI_PreviousPage")

        @available{MinUploadedAtFNVersion := 4030}
        Back<public>:input_action(logic) = MakeAsset(input_action(logic), "/Game/Input/EnhancedInput/UI/MenuNavigation/IA_UI_Back.IA_UI_Back")

        @doc("InventoryMenuMapping includes the following actions with default key bindings:\n{
        }  * Use: F/Gamepad Face Button Top\n{
        }  * Inspect: I/Gamepad Face Button Left\n{
        }  * Sort: V/Gamepad Right Thumbstick Button\n{
        }  * Drop: X/Gamepad Left Thumbstick Button")
        @available{MinUploadedAtFNVersion := 4000}
        InventoryMenuMapping<public>:input_mapping = MakeAsset(input_mapping, "/Game/Input/EnhancedInput/UI/InventoryMenu/IMC_UI_InventoryMenu.IMC_UI_InventoryMenu")

        @available{MinUploadedAtFNVersion := 4000}
        Use<public>:input_action(logic) = MakeAsset(input_action(logic), "/Game/Input/EnhancedInput/UI/InventoryMenu/IA_UI_Use.IA_UI_Use")

        @available{MinUploadedAtFNVersion := 4000}
        Inspect<public>:input_action(logic) = MakeAsset(input_action(logic), "/Game/Input/EnhancedInput/UI/InventoryMenu/IA_UI_Inspect.IA_UI_Inspect")

        @available{MinUploadedAtFNVersion := 4000}
        Sort<public>:input_action(logic) = MakeAsset(input_action(logic), "/Game/Input/EnhancedInput/UI/InventoryMenu/IA_UI_Sort.IA_UI_Sort")

        @available{MinUploadedAtFNVersion := 4000}
        Drop<public>:input_action(logic) = MakeAsset(input_action(logic), "/Game/Input/EnhancedInput/UI/InventoryMenu/IA_UI_Drop.IA_UI_Drop")

        @doc("CraftingMenuMapping includes the following actions with default key bindings:\n{
        }  * Craft: F/Gamepad Face Button Top\n{
        }  * Inspect: I/Gamepad Face Button Left\n{
        }  * Favorite: V/Gamepad Right Thumbstick Button\n{
        }  * Scrap: X/Gamepad Left Thumbstick Button")
        @available{MinUploadedAtFNVersion := 4000}
        CraftingMenuMapping<public>:input_mapping = MakeAsset(input_mapping, "/Game/Input/EnhancedInput/UI/CraftingMenu/IMC_UI_CraftingMenu.IMC_UI_CraftingMenu")

        @available{MinUploadedAtFNVersion := 4000}
        Craft<public>:input_action(logic) = MakeAsset(input_action(logic), "/Game/Input/EnhancedInput/UI/CraftingMenu/IA_UI_Craft.IA_UI_Craft")

        @available{MinUploadedAtFNVersion := 4000}
        Favorite<public>:input_action(logic) = MakeAsset(input_action(logic), "/Game/Input/EnhancedInput/UI/CraftingMenu/IA_UI_Favorite.IA_UI_Favorite")

        @available{MinUploadedAtFNVersion := 4000}
        Scrap<public>:input_action(logic) = MakeAsset(input_action(logic), "/Game/Input/EnhancedInput/UI/CraftingMenu/IA_UI_Scrap.IA_UI_Scrap")

        @doc("MapMenuMapping includes the following actions with default key bindings:\n{
        }  * Track: F/Gamepad Face Button Top\n{
        }  * PlaceMarker: P/Gamepad Face Button Left\n{
        }  * Reset: R/Gamepad Left Thumbstick Button\n{
        }  * ToggleView: V/Gamepad Right Thumbstick Button\n{
        }  * ZoomIn: Z/Gamepad Left Trigger\n{
        }  * ZoomOut: X/Gamepad Right Trigger")
        @available{MinUploadedAtFNVersion := 4000}
        MapMenuMapping<public>:input_mapping = MakeAsset(input_mapping, "/Game/Input/EnhancedInput/UI/MapMenu/IMC_UI_MapMenu.IMC_UI_MapMenu")

        @available{MinUploadedAtFNVersion := 4000}
        Track<public>:input_action(logic) = MakeAsset(input_action(logic), "/Game/Input/EnhancedInput/UI/MapMenu/IA_UI_Track.IA_UI_Track")

        @available{MinUploadedAtFNVersion := 4000}
        Reset<public>:input_action(logic) = MakeAsset(input_action(logic), "/Game/Input/EnhancedInput/UI/MapMenu/IA_UI_Reset.IA_UI_Reset")

        @available{MinUploadedAtFNVersion := 4000}
        PlaceMarker<public>:input_action(logic) = MakeAsset(input_action(logic), "/Game/Input/EnhancedInput/UI/MapMenu/IA_UI_PlaceMarker.IA_UI_PlaceMarker")

        @available{MinUploadedAtFNVersion := 4000}
        ToggleView<public>:input_action(logic) = MakeAsset(input_action(logic), "/Game/Input/EnhancedInput/UI/MapMenu/IA_UI_ToggleView.IA_UI_ToggleView")

        @available{MinUploadedAtFNVersion := 4000}
        ZoomIn<public>:input_action(logic) = MakeAsset(input_action(logic), "/Game/Input/EnhancedInput/UI/MapMenu/IA_UI_ZoomIn.IA_UI_ZoomIn")

        @available{MinUploadedAtFNVersion := 4000}
        ZoomOut<public>:input_action(logic) = MakeAsset(input_action(logic), "/Game/Input/EnhancedInput/UI/MapMenu/IA_UI_ZoomOut.IA_UI_ZoomOut")
        
        @available{MinUploadedAtFNVersion := 4100}
        TouchMapping<public>:input_mapping = MakeAsset(input_mapping, "/Game/Input/EnhancedInput/UI/IMC_TouchControl.IMC_TouchControl")
        
        @available{MinUploadedAtFNVersion := 4100}
        PointerSelect<public>:input_action(SpatialMath.vector3) = MakeAsset(input_action(SpatialMath.vector3), "/Game/Input/EnhancedInput/UI/Pointer/IA_PointerSelect.IA_PointerSelect")
        
        @available{MinUploadedAtFNVersion := 4120}
        PointerZoom<public>:input_action(SpatialMath.vector3) = MakeAsset(input_action(SpatialMath.vector3), "/Game/Input/EnhancedInput/UI/Pointer/IA_PointerZoom.IA_PointerZoom")

        @available{MinUploadedAtFNVersion := 4310}
        @experimental
        PointerRotate<public>:input_action(SpatialMath.vector3) = MakeAsset(input_action(SpatialMath.vector3), "/Game/Input/EnhancedInput/UI/Pointer/IA_PointerRotate.IA_PointerRotate")