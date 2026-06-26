# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Assets }
using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

CollidableMeshToolTip<localizes>:message = "Enable/disable collision on this mesh. If enabled, meshes may collide in the physics simulation."
QueryableMeshToolTip<localizes>:message = "Enable/disable spatial queries against this mesh. Disabling this field will also disable EntityEnteredEvent/EntityExitedEvent."
VisibleMeshToolTip<localizes>:message = "Enable/disable visibility of this mesh."
CanAffectNavigationMeshToolTip<localizes>:message = "When enabled, this mesh's collision can contribute to AI navigation. Still requires collision that blocks pawns; disable for decorative collision that AI should ignore."

@doc("Detail level tier required for a `mesh_component` to be rendered. Mirrors UE's `EDetailMode` so the ordinals line up with the `r.DetailMode` scalability CVar (Low=0, Medium=1, High=2, Epic=3).")
detail_mode<epic_internal><native> := enum:
    @doc("Always rendered. Equivalent to UE's `DM_Low`.")
    Low
    @doc("Rendered when `r.DetailMode` is at least 1. Equivalent to UE's `DM_Medium`.")
    Medium
    @doc("Rendered when `r.DetailMode` is at least 2. Equivalent to UE's `DM_High`.")
    High
    @doc("Rendered only when `r.DetailMode` is 3. Equivalent to UE's `DM_Epic`.")
    Epic

@doc("Used to render a `mesh` at the location of this entity. A mesh is a set of polygons that can be used to represent shapes {
     }in the world such as:\n{
     }  * foliage and terrain decorations\n{
     }  * movers (for example, doors and lifts)\n{
     }  * procedurally created buildings\n{
     }\n{
     }Dependencies:\n{
     }  * `transform_component` on the entity positions the mesh.")

mesh_component<native><public> := class<epic_internal><final_super>(component, enableable, bounded, property_changed_interface):

    # component interface
    OnInitializedInternal<native><override>():void
    OnUninitializingInternal<native><override>():void
    OnAddedToSceneInternal<native><override>():void
    OnRemovingFromSceneInternal<native><override>():void
    OnBeginSimulationInternal<native><override>():void
    OnEndSimulationInternal<native><override>():void

    @doc("The `mesh` to be rendered by this `mesh_component`.")
    Mesh<epic_internal><native>:mesh = mesh{}

    @doc("Get an array of the materials assigned to this mesh's slots.")
    GetMaterials<native><epic_internal>()<transacts>:generator(material)

    @doc("Enables rendering of this mesh.")
    Enable<native><override>():void

    @doc("Disables rendering of this mesh.")
    Disable<native><override>():void

    @doc("Succeeds if the component is enabled, fails if it's disabled.")
    IsEnabled<native><override>()<decides><transacts>:void
    
    # Need a replicated property to indicate to the client whether this is a standalone component or wrapping actor based functionality
    @replicated("")
    var bWantsImplementation<private><native>:logic=true

    @doc("If the mesh should be rendered.")
    @editable
    # Need a replicated property to indicate to the client whether this is enabled
    @replicated("RepNotify")
    var Enabled<private><native>:logic=true

    @doc("Enable/disable collision on this mesh. If enabled, meshes may collide in the physics simulation.")
    var Collidable<public><getter(GetCollidable)><setter(SetCollidable)>:logic = external{}

    @doc("Enable/disable spatial queries against this mesh. Disabling this field will also disable EntityEnteredEvent/EntityExitedEvent.")
    var Queryable<public><getter(GetQueryable)><setter(SetQueryable)>:logic = external{}

    @doc("Enable/disable visibility of this mesh.")
    var Visible<public><getter(GetVisible)><setter(SetVisible)>:logic = external{}

    @doc("Triggered at the beginning of each tick when another entity first overlaps this entity.")
    @transient
    EntityEnteredEvent<public><native><predicts>:listenable(entity) = subscribable_event_intrnl(entity){}

    @doc("Triggered at the beginning of each tick when another entity is no longer overlapping this entity")
    @transient
    EntityExitedEvent<public><native><predicts>:listenable(entity) = subscribable_event_intrnl(entity){}

    @experimental
    @transient
    @available{MinUploadedAtFNVersion := 4100} # generator version dependency
    CollisionEnteredEvent<epic_internal><native>:listenable(generator(collision_hit)) = subscribable_event_intrnl(generator(collision_hit)){}

    @experimental
    @transient
    @available{MinUploadedAtFNVersion := 4100} # generator version dependency
    CollisionEvent<epic_internal><native>:listenable(generator(collision_hit)) = subscribable_event_intrnl(generator(collision_hit)){}

    @experimental
    @transient
    @available{MinUploadedAtFNVersion := 4100} # generator version dependency
    CollisionExitedEvent<epic_internal><native>:listenable(generator(collision_volume_pair)) = subscribable_event_intrnl(generator(collision_volume_pair)){}

    @experimental
    GetRigidBody<epic_internal><native>()<transacts>:rigid_body

    # TODO: When Verse Accessibility is completed (i.e.: Verse determines if the current scope would be allowed to see a reference to a field and disallows it), this should not
    # return inaccessible mesh_part fields. 
    # e.g.: 
    # - Verse Class Editor user defines a <private> mesh_part field. 
    # - Outer scope does GetMeshParts(): The returned array will not contain that mesh_part. 
    # - The mesh_component itself does GetMeshParts(): The returned array will contain that mesh_part, as the scope can see the field. 
    # TODO: Once Verse field reflection is completed (i.e.: MyPart<mesh_part_field>:mesh_part), remove <native> implementation and just have this use Verse field reflection. 
    @doc("Get mesh_part's on this mesh_component.")
    @experimental
    @available{MinUploadedAtFNVersion := 4110}
    GetMeshParts<native><public>()<transacts>:[]mesh_part

    # Begin Collidable implementation
    @editable:
        ToolTip := CollidableMeshToolTip
    @display_name("Collidable")
    @replicated("RepNotify")
    var CollidableInternal<private><native>:logic = true
    GetCollidable<private>(:accessor)<transacts>:logic = CollidableInternal
    SetCollidable<private><native>(:accessor, NewCollidable:logic)<transacts>:void
    OnRep_CollidableInternal<private><native>()<transacts>:void
    # End Collidable implementation

    # Begin Queryable implementation
    @editable:
        ToolTip := QueryableMeshToolTip
    @display_name("Queryable")
    @replicated("RepNotify")
    var<private> QueryableInternal<private><native>:logic = true
    GetQueryable<private>(:accessor)<transacts>:logic = QueryableInternal
    SetQueryable<private><native>(:accessor, NewQueryable:logic)<transacts>:void
    OnRep_QueryableInternal<private><native>()<transacts>:void
    # End Queryable implementation

    # Begin Visible implementation
    @editable:
        ToolTip := VisibleMeshToolTip
    @display_name("Visible")
    @replicated("RepNotify")
    var<private> VisibleInternal<private><native>:logic = true

    GetVisible<private>(:accessor)<transacts>:logic =
        VisibleInternal

    SetVisible<private>(:accessor, NewVisible:logic)<transacts>:void =
        if(VisibleInternal <> NewVisible):
            set VisibleInternal = NewVisible

    OnRep_VisibleInternal<private><native>()<transacts>:void
    # End Visible implementation

    # Begin CanAffectNavigation implementation
    # Epic-internal for now. Authoring-time setting mirroring bCanEverAffectNavigation: set in the editor and
    # replicated like the sibling collision flags, then applied to the body at init. There is no API to change it
    # at runtime, and runtime changes are not supported yet (they would not re-dirty an already-built navmesh).
    # A future mutable "currently affects navigation" toggle, gated by this, can add that.
    @editable:
        EpicOnly := true
        ToolTip := CanAffectNavigationMeshToolTip
    @display_name("Can Affect Navigation")
    @category("Epic Internal")
    @replicated("RepNotify")
    var CanAffectNavigationInternal<private><native>:logic = true
    GetCanAffectNavigation<epic_internal>()<transacts>:logic = CanAffectNavigationInternal
    OnRep_CanAffectNavigationInternal<private><native>()<transacts>:void
    # End CanAffectNavigation implementation

    OnRep_Enabled<private><native>():void
    OnPropertyChangedFromVerse<native><override>(PropertyName:string)<transacts>:void

    ###########################################################################
    # FN1 Internal Extensions BEGIN

    @editable:
        EpicOnly := true
    @doc("Whether to hide this mesh in game, if the mesh is Visible.")
    @category("Epic Internal")
    @experimental
    var HiddenInGame<native><epic_internal>:logic = false

    @editable:
        EpicOnly := true
    @doc("Controls whether this mesh should cast a shadow or not.")
    @category("Epic Internal")
    var CastShadow<native><epic_internal>:logic = true

    @editable:
        EpicOnly := true
    @doc("Whether this mesh should cast dynamic shadows as if it were a two sided material.")
    @category("Epic Internal")
    var CastShadowAsTwoSided<native><epic_internal>:logic = false

    @editable:
        EpicOnly := true
    @doc("If true, the mesh will cast shadows even if HiddenInGame is true.")
    @category("Epic Internal")
    var CastHiddenShadow<native><epic_internal>:logic = false

    @editable:
        EpicOnly := true
    @doc("Controls whether the mesh should influence indirect lighting.")
    @category("Epic Internal")
    var AffectDynamicIndirectLighting<native><epic_internal>:logic = true

    @editable:
        EpicOnly := true
    @doc("Controls whether the mesh should affect indirect lighting when hidden.")
    @category("Epic Internal")
    var AffectIndirectLightingWhileHidden<native><epic_internal>:logic = false

    @editable:
        EpicOnly := true
    @doc("Whether this mesh should allow decals.")
    @category("Epic Internal")
    @experimental
    var ReceivesDecals<native><epic_internal>:logic = true

    @editable:
        EpicOnly := true
    @doc("If true, this mesh is rendered into the CustomDepth pass (used for outlines and other stencil-based effects).")
    @category("Epic Internal")
    var RenderCustomDepth<native><epic_internal>:logic = false

    @editable:
        EpicOnly := true
    @doc("Value (0-255) written to the stencil buffer in the CustomDepth pass when RenderCustomDepth is enabled (requires project setting or r.CustomDepth == 3).")
    @category("Epic Internal")
    var CustomDepthStencilValue<native><epic_internal>:int = 0

    @editable:
        EpicOnly := true
    @doc("Controls the sort priority of this mesh if it is translucent.")
    @category("Epic Internal")
    var TranslucencySortPriority<native><epic_internal>:int = 0

    @editable:
        EpicOnly := true
    @doc("When enabled this mesh will never be culled by distance.")
    @category("Epic Internal")
    @experimental
    var NeverDistanceCull<native><epic_internal>:logic = false

    @editable:
        EpicOnly := true
    @doc("When enabled, the component will be rendering into the far shadow cascades (only for directional lights).")
    @category("Epic Internal")
    var CastFarShadow<native><epic_internal>:logic = false

    @editable:
        EpicOnly := true
    @doc("Whether this component should create a per-object shadow that gives higher effective shadow resolution.")
    @category("Epic Internal")
    var CastInsetShadow<native><epic_internal>:logic = false

    @editable:
        EpicOnly := true
    @doc("Whether this component should cast contact shadows.")
    @category("Epic Internal")
    var CastContactShadow<native><epic_internal>:logic = false

    @editable:
        EpicOnly := true
    @doc("Whether this component should be affected by lighting in channel 0.")
    @category("Epic Internal")
    var AffectedByLightingChannel0<native><epic_internal>:logic = true

    @editable:
        EpicOnly := true
    @doc("Whether this component should be affected by lighting in channel 1.")
    @category("Epic Internal")
    var AffectedByLightingChannel1<native><epic_internal>:logic = false

    @editable:
        EpicOnly := true
    @doc("Whether this component should be affected by lighting in channel 2.")
    @category("Epic Internal")
    var AffectedByLightingChannel2<native><epic_internal>:logic = false

    @editable:
        EpicOnly := true
    @doc("If true, this component will be visible in ray traced reflections. Screen space traces will ignore this flag, as they directly sample SceneColor")
    @category("Epic Internal")
    var VisibleInReflections<native><epic_internal>:logic = true

    @editable:
        EpicOnly := true
    @doc("Minimum scalability `r.DetailMode` tier required to render this mesh. If the current scalability tier is lower than this value, no render scene proxy is created. Re-evaluated automatically when the player's quality settings change.")
    @category("Epic Internal")
    @experimental
    var DetailMode<native><epic_internal>:detail_mode = detail_mode.Low

    # FN1 Internal Extensions END
    ###########################################################################

    ############################
    # bounded implementation
    ############################
    @doc("Returns the bounded box of this component, in world space.")
    GetBoundedGlobalBox<override><native>()<reads>:bounded_box

    @doc("Returns the bounded box of this component, in local space.")
    GetBoundedLocalBox<override><native>()<reads>:bounded_box

    @doc("Cached bounds used when the owning entity is not initialized.")
    @experimental
    @experimental_always_overridden
    CachedLocalBounds<native><epic_internal>:bounded_box = bounded_box{}

    @doc("Triggers ComputePlayerPrimitiveDataEvent on each client, once per local player, passing UserData to the callbacks.")
    InvalidatePlayerPrimitiveData<epic_internal>(UserData:player_primitive_data_payload):void =
        # The invalidation works by subscribing a dummy function on UserData to PlayerPrimitiveDataTransportEvent,
        # effectively replicating the UserData object to the client and triggering a client side C++ delegate,
        # signalling the client to invoke the callbacks registered to ComputePlayerPrimitiveDataEvent.
        if (PrevSub := PrevTransportEventSubscription?):
            PrevSub.Cancel()
        set PrevTransportEventSubscription = option{UserData.SubscribeToEvent(PlayerPrimitiveDataTransportEvent)}

    @transient
    @doc("Subscribe to set this mesh's custom primitive data per local player. The server triggers it with InvalidatePlayerPrimitiveData.")
    ComputePlayerPrimitiveDataEvent<epic_internal><native><predicts>:listenable(player_primitive_data_context) = subscribable_event_intrnl(player_primitive_data_context){}

    # The payload subscribes to this on the server, triggering a client side C++ delegate (OnPredictsFuncRegistered) which dispatches ComputePlayerPrimitiveDataEvent per local player.
    @transient
    PlayerPrimitiveDataTransportEvent<private><native><predicts>:subscribable_event_intrnl() = subscribable_event_intrnl(){}
    var PrevTransportEventSubscription<private>:?cancelable = false
