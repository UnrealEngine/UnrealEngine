// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessUObjectBindingsInternal.h"
#include "NessPropertyBindingFactories.h"
#include "NessRoundtripTest.h"
#include "NessUObjectRuntime.h"
#include "Logging/StructuredLog.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Templates/UniquePtr.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace UE::Ness
{

////////////////////////////////////////////////////////////////////////////////////////////////

using FReverseDependencies = TMap<FBindId, TSet<FBindId>>;

struct FStructSupport
{
	FStructSupport();

	void					ClassifyBoundStruct(FBindId Id, const UStruct* Struct, const TSet<FBindId>& Dependencies, FReverseDependencies* ReverseDependencies);
	void					ComputeUnsupportedStructs(const FReverseDependencies& ReverseDependencies);

	bool					IsUnsupported(FBindId Id) const		{ return UnsupportedStructs.Contains(Id); }
	const TSet<FBindId>*	FindUnsupported(FBindId Id) const	{ return UnsupportedStructs.Find(Id); }

private:
	bool					IsExplicitlySupported(const UScriptStruct* Struct) const;
	bool					HasUnsupportedSerializer(const UScriptStruct* Struct) const;
	void					ComputeUnsupportedStruct(FBindId Id, const TSet<FBindId>& DirectDependencies);

	// Custom-serialize structs allowed anyway: their serializer is schema-faithful, or Ness custom-binds them.
	TSet<FName>						AllowedStructs;
	// Struct bind id -> set of unsupported struct bind ids it transitively contains.
	TMap<FBindId, TSet<FBindId>>	UnsupportedStructs;
};

////////////////////////////////////////////////////////////////////////////////////////////////

FGlobals::FGlobals()
: Enums(FDebugIds(Names))
, Schemas(FDebugIds(Names))
, Metadatas(FDebugIds(Names))
, Customs(FDebugIds(Names))
, Scopes(Names)
, EnumIds(Scopes, Names)
, Structs(Scopes, Names)
, Properties(Scopes, Names)
, Typenames(Names)
, Members(Names)
, VersePrimitiveIds(Scopes, Names)
, Debug(Names)
, Factories(MakeUnique<FPropertyBindingFactories>())
, StructSupport(MakeUnique<FStructSupport>())
{}

FGlobals::~FGlobals() = default;

FGlobals GUE;

////////////////////////////////////////////////////////////////////////////////////////////////

static FScopeId IndexScope(const UObject* Object)
{
	// This wouldn't be needed in an intrusive or cached solution
	TArray<FFlatScopeId, TInlineAllocator<64>> ReversedOuters;
	for (const UObject* Outer = Object; Outer; Outer = Outer->GetOuter())
	{
		ReversedOuters.Add(GUE.Names.NameScope(Outer->GetFName()));
	}
	return GUE.Names.NestReversedScopes(ReversedOuters);
}

FType IndexType(const UField* Field)
{
	return { IndexScope(Field->GetOuter()), GUE.Names.MakeTypename(Field->GetFName()) };
}

FType IndexMetaType(const UField* Field)
{
	return { IndexScope(Field), GUE.Names.MakeTypename("Meta") };
}

FType IndexStructDefaultInstance(const UStruct* Struct)
{
	return { IndexScope(Struct), GUE.Names.MakeTypename("Default") };
}

static EMemberPresence GetOccupancy(const UStruct* Struct)
{
	if (Struct->HasAnyCastFlags(CASTCLASS_UScriptStruct))
	{
		EStructFlags Flags = static_cast<const UScriptStruct*>(Struct)->StructFlags;
		return (Flags & (STRUCT_Immutable | STRUCT_Atomic)) ? EMemberPresence::RequireAll : EMemberPresence::AllowSparse;
	}
	return EMemberPresence::AllowSparse;
}

//todo: improved solution to determine native
bool IsTypeNative(FType Type)
{
	FScopeId Scope = Type.Scope;
	if (Scope != NoId)
	{
		while (!Scope.IsFlat())
		{
			Scope = GUE.Names.Resolve(Scope.AsNested()).Outer;
		}
		FSensitiveName Name = GUE.Names.ResolveName(Scope.AsFlat().Name);
		if (!Name.ToName().GetPlainNameString().StartsWith("/Script"))
		{
			return false;
		}
	}
	if (Type.Name.IsParametric())
	{
		FParametricTypeView View = GUE.Names.Resolve(Type.Name.AsParametric());
		for (FType ParamType : View.GetParameters())
		{
			if (!IsTypeNative(ParamType))
			{
				return false;
			}
		}
	}
	return true;
}

bool IsStaticArrayType(FType Type)
{
	if (Type.Name.IsParametric())
	{
		FParametricTypeView View = GUE.Names.Resolve(Type.Name.AsParametric());
		return View.Name && View.Name.Get() == GUE.Typenames.StaticArray;
	}
	return false;
}

////////////////////////////////////////////////////////////////////////////////////////////////

static EPropertyFlags GDontBind;

static const UStruct* FindNearestStructToBind(const UStruct* Struct);

bool ShouldBind(const FProperty* Property)
{
	if (Property->PropertyFlags & GDontBind)
	{
		return false;
	}

	// Direct members of structs with no serializable state can safely be excluded from the schema
	// as an optimization. For TPS compliance such an exclusion is not applicable for container properties.
	if (HasAny<CASTCLASS_FStructProperty>(Property->GetCastFlags()))
	{
		return !!FindNearestStructToBind(static_cast<const FStructProperty*>(Property)->Struct);
	}

	return true;
}

// Helper to enable serializing empty UObject and UScriptStructs as their super class.
//
// E.g. FVector_NetQuantize10 is a pure runtime abstraction serialized as FVector.
//		FAttenuationSubmixSendSettings is just a FSoundSubmixSendInfoBase but has a different
//		default constructor that matters in sparse delta serialization.
//		UObjects are never instantiated during serialization so can be safely simplified.
//
// This heuristic might need more tuning
static bool ShouldBindAsSelf(const UStruct* Struct)
{
	for (const FField* Field = Struct->ChildProperties; Field; Field = Field->Next)
	{
		checkSlow(Field->IsA<FProperty>());
		if (ShouldBind(static_cast<const FProperty*>(Field)))
		{
			return true;
		}
	}

	if (const UScriptStruct* ScriptStruct = Cast<const UScriptStruct>(Struct))
	{
		if (ScriptStruct->StructFlags & STRUCT_SerializeNative)
		{
			return true;
		}
		if (!(ScriptStruct->StructFlags & STRUCT_ZeroConstructor))
		{
			return true;
		}
	}

	// Todo: Optimize this and replace with a UHT-generated CLASS_HasSerializer (similar to STRUCT_SerializeNative)
	// or with some ness specific mechanism. Needs to catch classes where the custom binding may not exist yet.
	return GUE.Customs.FindStruct(GUE.Names.IndexBindId(IndexType(Struct))) != nullptr;
}

static const UStruct* FindNearestStructToBind(const UStruct* Struct)
{
	for (const UStruct* It = Struct; It; It = It->GetInheritanceSuper())
	{
		if (ShouldBindAsSelf(It))
		{
			return It;
		}
	}
	return nullptr;
}

const UScriptStruct* GetEffectiveStruct(const UScriptStruct* InStruct)
{
	const UStruct* Found = FindNearestStructToBind(InStruct);
	return static_cast<const UScriptStruct*>(Found ? Found : InStruct);
}

const UClass* FindEffectiveClass(const UClass* InClass)
{
	// Duplicate the ShouldBindStructSchema class filter that is currently not part of the inner ShouldBindAsSelf heuristic
	if (InClass && !InClass->HasAnyClassFlags(CLASS_NewerVersionExists))
	{
		return static_cast<const UClass*>(FindNearestStructToBind(InClass));
	}
	return nullptr;
}

static const UStruct* GetSuperToBind(const UStruct* Struct)
{
	return FindNearestStructToBind(Struct->GetInheritanceSuper());
}

// Should this UStruct have a struct schema?
// This heuristic might need more tuning
static bool ShouldBindStructSchema(const UStruct* Struct)
{
	if (Struct->HasAnyCastFlags(CASTCLASS_UFunction))
	{
		// Never bind native functions
		if (static_cast<const UFunction*>(Struct)->FunctionFlags & FUNC_Native)
		{
			return false;
		}
		if (Struct->GetPackage()->HasAnyPackageFlags(PKG_CompiledIn))
		{
			return false;
		}

		const UClass* OuterClass = Struct->GetTypedOuter<UClass>();
		check(OuterClass);

		// Always bind all data defined functions based on their outer class
		return ShouldBindStructSchema(OuterClass);
	}
	if (Struct->HasAnyCastFlags(CASTCLASS_UClass))
	{
		const UClass* Class = static_cast<const UClass*>(Struct);
		// Never bind REINST_/TRASHCLASS_ classes retired by blueprint recompilation
		if (Class->HasAnyClassFlags(CLASS_NewerVersionExists))
		{
			return false;
		}
		// Never bind empty native classes
		if (Class->HasAnyClassFlags(CLASS_Native))
		{
			return ShouldBindAsSelf(Struct);
		}
		// Always bind all data defined classes
		return true;
	}
	// Always bind all UScriptStructs, including empty ones.
	// Unlike classes, they may be referenced, saved and used in numerous ways like in
	// typed containers or in custom bound dynamic struct members, see e.g. FInstancedStructBinding
	check(Struct->HasAnyCastFlags(CASTCLASS_UScriptStruct));

	// todo: find out if we need to support > 16 alignment (currently struct defaults are aligned to 16)
	// see /Script/TedsQueryStack.ScratchArrayTestOverAligned
	const UScriptStruct::ICppStructOps* Ops = static_cast<const UScriptStruct*>(Struct)->GetCppStructOps();
	if (Ops && Ops->GetAlignment() > 16)
	{
		UE_LOGFMT(LogNessUObject, Warning, " {Struct} not bound (alignment {Align} > {MaxAlign})", Struct->GetPathName(), Ops->GetAlignment(), 16);
		return false;
	}

	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////
// Strict-save classification (bind time): each bound type seeds UnsupportedStructs or records its
// member-struct dependency edges, ComputeUnsupportedStructs() closes over those edges, save-time
// skip is a single UnsupportedStructs lookup.

// Populates the allowlist: compile-time knowledge, not runtime/CLI input (todo: non-hardcoded mechanism).
FStructSupport::FStructSupport()
{
	AllowedStructs =
	{
		////////////////////////////////////////////////////////////////////////////////////////
		// Schema-bindable structs: declare a custom serializer but their current-version on-disk data
		// is fully captured by their reflected properties, so they round-trip faithfully through the
		// schema binding.
		////////////////////////////////////////////////////////////////////////////////////////

		// Core math (noexport intrinsic USTRUCTs; operator<< / SerializeFromMismatchedTag write exactly the reflected components)
		"Vector",					// operator<< writes X/Y/Z; SerializeFromMismatchedTag only does LWC float/double variant conversion of the same components
		"Rotator",					// operator<< writes Pitch/Yaw/Roll
		"Quat",						// operator<< writes X/Y/Z/W
		"Quat4f",					// TQuat<float>: X/Y/Z/W
		"Vector2D",					// operator<< writes X/Y (structured + LWC variants, same components)
		"Vector2f",					// TVector2<float>: X/Y
		"Vector3f",					// TVector<float>: X/Y/Z
		"Vector4",					// operator<< writes X/Y/Z/W (LWC variant)
		"Vector4f",					// TVector4<float>: X/Y/Z/W
		"Vector4d",					// TVector4<double>: X/Y/Z/W
		"Plane",					// FPlane : FVector + reflected W; SerializeFromMismatchedTag/operator<< write exactly X/Y/Z/W
		"IntPoint",					// operator<< writes int32 X/Y
		"IntVector",				// TIntVector3: int32 X/Y/Z
		"IntVector2",				// TIntVector2: int32 X/Y
		"Box",						// operator<< writes Min/Max/IsValid - the validity flag is a reflected bool UPROPERTY, not hidden state
		"Matrix",					// operator<< writes 16 floats == the 4 reflected FPlane rows (XPlane/YPlane/ZPlane/WPlane), byte-identical
		"FrameNumber",				// sole member int32 Value is reflected

		// Material expression inputs (noexport USTRUCTs; SerializeExpressionInput/SerializeMaterialInput write only the reflected base + constant fields)
		"ExpressionInput",			// version-gated (old data falls back to tagged), else writes reflected Expression/OutputIndex/InputName/Mask/MaskR..A
		"MaterialAttributesInput",	// SerializeExpressionInput only; extra PropertyConnectedMask is UPROPERTY(transient) and not serialized
		"VectorMaterialInput",		// base fields + reflected UseConstant + FVector3f Constant
		"ScalarMaterialInput",		// base fields + reflected UseConstant + float Constant
		"Vector2MaterialInput",		// base fields + reflected UseConstant + ConstantX/ConstantY (== the FVector2f Constant bytes)
		"ColorMaterialInput",		// current path writes base + UseConstant + FLinearColor Constant; legacy FColor path migrates into the same reflected fields

		// Core / property containers
		"EdGraphPinType",			// writes exactly the reflected pin fields + FString->FName / asset->softobject legacy migration
		"PerPlatformFloat",			// TPerPlatformProperty: reflected Default/PerPlatform + cook-time strip flag
		"PerPlatformInt",
		"PerPlatformBool",
		"PerPlatformFrameRate",
		"PerQualityLevelInt",		// reflected Default/PerQuality + bCooked marker + quality-level strip
		"PerQualityLevelFloat",
		"MaterialOverrideNanite",	// cook-time strip flag + hard ref mirroring the reflected editor property; else tagged fallback
		"SoftClassPath",			// FSoftClassPath: persists reflected AssetPath + SubPathString via SerializePath fixups
		"SoftObjectPath",			// FSoftObjectPath: schema bound for plain batch and custom bound for linker
		"DeprecateSlateVector2D",	// always writes reflected FVector2f base; mismatched-tag only converts legacy 2d/2f
		"ScalableFloat",			// persisted Value/Curve/RegistryType are UPROPERTY; PostSerialize clears transient cache
		"DataTableRowHandle",		// PostSerialize only registers searchable name; DataTable/RowName reflected
		"Key",						// only reflected state is KeyName; KeyDetails is a runtime cache
		"KeyHandleMap",				// FKeyHandleMap::Serialize only writes when Ar.IsTransacting(); FIndexedCurve regenerates the handles lazily
		"NavAgentSelector",			// PackedBits uint32 is the union alias of the reflected bSupportsAgentN bitfields

		// Curves / animation data
		"RichCurveKey",				// hand-writes all nine reflected key fields untagged; heals invalid enum on load
		"AnimCurveBase",			// base Serialize returns false (tagged fallback); PostSerialize is version-only
		"TransformCurve",			// FAnimCurveBase; members are FVectorCurves (reflected)
		"VectorCurve",				// FAnimCurveBase; sole member FRichCurve FloatCurves[3] (reflected) - unshadowed once TransformCurve is marked
		"FloatCurve",
		"AnimNotifyEvent",			// version stamp + tagged fallback; PostSerialize assigns Guid; cached name not serialized
		"AnimSyncMarker",			// SerializeTaggedProperties over reflected fields + invalid-Guid fixup
		"RawAnimSequenceTrack",		// bulk-encodes reflected Pos/Rot/Scale key arrays
		"AlphaBlend",				// version stamp + default fixup; tagged fallback; all fields reflected
		"InputAlphaBoolBlend",		// version stamp + default fixup; tagged fallback
		"AnimationCurveIdentifier",	// PostSerialize migrates deprecated InternalName; live fields reflected
		"PoseDataContainer",		// version stamp + tagged fallback; SortedCurveIndices is a rebuilt cache
		"ConstraintInstance",		// version stamps + tagged fallback; PostSerialize migrates into reflected ProfileInstance

		// MovieScene / sequencer
		"MovieSceneFloatChannel",	// bulk-encodes the same reflected Times/Values/DefaultValue/extrap/TickResolution
		"MovieSceneDoubleChannel",
		"MovieScenePropertyBinding",// editor PostSerialize recomputes a flag from reflected PropertyPath
		"MovieSceneObjectBindingID",// PostSerialize upgrades deprecated Space into reflected ResolveParentIndex

		// Sound / Slate / UI styles
		"SoundSubmixSendInfo",		// PostSerialize legacy LPF/HPF migration only; all reflected
		"SoundSourceBusSendInfo",
		"SoundAttenuationSettings",	// PostSerialize legacy migration; AddStructReferencedObjects only collects reflected ref
		"SlateFontInfo",			// tagged-property default; runtime-only CompositeFont/FontFallback never serialized
		"FontOutlineSettings",		// FFontOutlineSettings::Serialize returns false -> falls back to tagged property serialization
		"FontData",					// version-stamped, tagged fallback; cooked path writes reflected props + bIsCooked
		"FontCharacter",			// writes exactly the six reflected fields
		"ButtonStyle",				// editor PostSerialize migrates legacy sound names into reflected FSlateSound
		"ComboBoxStyle",
		"EditedDocumentInfo",		// PostSerialize migrates legacy hard ref into reflected soft path

		// World / rendering settings
		"InteriorSettings",			// PostSerialize rescales legacy reflected LPF fields
		"ReverbSettings",			// PostSerialize loads replacement asset (reflected) from deprecated enum
		"PostProcessSettings",		// version stamps then tagged fallback; PostSerialize legacy migration
		"HierarchicalSimplification",// version stamp + deprecated-flag migration
		"MeshMergingSettings",		// deprecated-property fixup; non-reflected MergeType never serialized

		// Gameplay tags / abilities
		"GameplayTag",				// operator<< writes only the reflected TagName; PostSerialize applies redirects
		"GameplayTagContainer",		// writes reflected GameplayTags; ParentTags is a recomputed transient cache
		"GameplayAttribute",		// Attribute is a TFieldPath UPROPERTY; editor-only PostSerialize
		"GameplayEffectModifierMagnitude",// clears unused reflected sub-structs then tagged fallback

		// Property bags (explicit Ness property-bag support)
		"InstancedPropertyBag",		// handled by Ness's explicit FInstancedPropertyBag / property-bag binding

		// Niagara (FNiagaraTypeDefinitionHandle is custom-bound by FNiagaraTypeDefinitionHandleBinding)
		"NiagaraVariable",
		"NiagaraVariableBase",		// TypeDefHandle round-trips via FNiagaraTypeDefinitionHandleBinding
		"NiagaraVariableWithOffset",
		"NiagaraDataChannelVariable",
		"VMExternalFunctionBindingInfo",// SerializeTaggedProperties + legacy Specifiers migration; reflected
		"NiagaraDataInterfaceGPUParamInfo",// writes only reflected HLSL symbol / class name / functions

		// PCG
		"PCGPinProperties",			// PostSerialize migrates a deprecated bool; reflected
		"PCGAttributePropertySelector",// version stamp + tagged fallback; legacy migration; reflected
		"PCGAttributePropertyInputSelector",
		"PCGAttributePropertyOutputSelector",
		"PCGAttributePropertyOutputNoSourceSelector",
		"PCGWorldRayHitQueryParams",// PostSerialize migration only; all reflected
		"PCGRuntimeGenerationRadii",// reflected radii; private Hash is a recomputed cache
		"PCGDataPtrWrapper",		// serializes only the reflected Data ptr; weak ref/counts are transient
		"PCGPoint",					// delta bitmask over the same 8 reflected fields

		// Optimus / StateTree / Nav / Blueprint / misc
		"OptimusDataTypeRef",		// PostSerialize only; TypeName/TypeObject reflected
		"OptimusDataDomain",		// PostSerialize legacy migration; all reflected
		"StateTreeTransition",		// PostSerialize migrates deprecated event tag; reflected
		"StateTreeStateLink",		// version stamp + tagged fallback + PostSerialize migration
		"StateTreeReference",		// version stamp + PostSerialize rebuilds parameter bag; reflected
		"StateTreePropertyPathBinding",// editor-only PostSerialize; paths reflected
		"NavigationLink",			// base PostSerialize legacy migration; runtime-only NavLinkId not serialized
		"NavigationSegmentLink",
		"NavLinkGenerationJumpConfig",// SerializeTaggedProperties + deprecated AreaClass migration
		"NavLinkGenerationJumpDownConfig",
		"GraphReference",			// PostSerialize only; MacroGraph/GraphBlueprint/GraphGuid reflected
		"ModuleReferenceData",		// PostSerialize migrates deprecated soft-class ref; reflected
		"AnimNode_ControlRig",		// PostSerialize migrates deprecated class refs; no non-reflected on-disk state
		"StructVariableDescription",// PostSerialize legacy flag fixup; reflected

		////////////////////////////////////////////////////////////////////////////////////////
		// Custom-bound structs: round-trip by construction. DeclNames from FNessBindingScope +
		// the CustomBind*Types entry points.
		////////////////////////////////////////////////////////////////////////////////////////

		// NessUObject core (FNessBindingScope)
		"Transform",					// FTransform
		"Guid",							// FGuid
		"Color",						// FColor
		"LinearColor",					// FLinearColor
		"FieldPath",					// FFieldPath
		"InstancedStruct",				// FInstancedStruct
		"InstancedStructContainer",		// FInstancedStructContainer
		"InstancedStructTypeHandle",	// bound in NessUObjectSave.cpp
		"PropertyBagContainerTypes",	// FPropertyBagContainerTypes
		"PropertyBagMeta",				// FPropertyBagMeta
		"NumberFormattingOptions",		// FNumberFormattingOptions
		"Text",							// FText (top-level dynamic-struct binding)
		"TextId",						// FTextId
		"TextFormat",					// FTextFormat
		"FormatArgumentValue",			// FFormatArgumentValue

		// NessEngine plugin (CustomBindEngineTypes)
		"GameplayEffectVersion",		// FGameplayEffectVersion
		"MovieSceneFrameRange",			// FMovieSceneFrameRange

		// NessEngine plugin (CustomBindAnimationTypes)
		"AnimationAttributeIdentifier",	// FAnimationAttributeIdentifier
		"AttributeCurve",				// FAttributeCurve

		// NessEngine plugin (CustomBindNiagaraTypes)
		"NiagaraTypeDefinition",		// FNiagaraTypeDefinition
		"NiagaraTypeDefinitionHandle",	// FNiagaraTypeDefinitionHandle

		// NessEngine plugin (CustomBindStateTreeTypes)
		"StateTreeInstanceData",		// FStateTreeInstanceData

		// NessEngine plugin (CustomBindRigVMTypes)
		"RigVMPropertyBag",				// FRigVMPropertyBag

		// VerseNess plugin module
		"VerseRational",				// FVerseRational
		"VerseString",					// FVerseString
		"VerseFunction",				// FVerseFunction
		"ReferencePropertyValue",		// FReferencePropertyValue

		// Verse VNI (UHT-generated UVerseStructs, named <Module>_<VerseName>)
		"SpatialMath_vector3",		// FVVector3: editor-only Serialize returns false (version stamp + tagged fallback); PostSerialize only flips/repairs the reflected Left on pre-VerseRightToLeftHandedness data
	};
}

// Explicitly supported: Ness custom-binds it or its custom serializer is schema-faithful (see
// AllowedStructs). Static list rather than GUE.Customs.FindStruct so the answer is
// bind-order independent.
bool FStructSupport::IsExplicitlySupported(const UScriptStruct* Struct) const
{
	return AllowedStructs.Contains(Struct->GetFName());

	// todo: something along those lines...
	/*UScriptStruct::ICppStructOps* CppStructOps = Struct->GetCppStructOps();
	return CppStructOps && CppStructOps->HasNessSerialize();*/
}

bool FStructSupport::HasUnsupportedSerializer(const UScriptStruct* Struct) const
{
	return !!(Struct->StructFlags & STRUCT_SerializeNative) && !IsExplicitlySupported(Struct);
}

void FStructSupport::ComputeUnsupportedStruct(FBindId Id, const TSet<FBindId>& DirectDependencies)
{
	TSet<FBindId> ComputedUnsupportedDependencies;
	for (FBindId Dependency : DirectDependencies)
	{
		if (const TSet<FBindId>* UnsupportedDependencies = UnsupportedStructs.Find(Dependency))
		{
			ComputedUnsupportedDependencies.Append(*UnsupportedDependencies);
		}
	}

	if (!ComputedUnsupportedDependencies.IsEmpty())
	{
		UnsupportedStructs.Add(Id, MoveTemp(ComputedUnsupportedDependencies));
	}
}

void FStructSupport::ClassifyBoundStruct(FBindId Id, const UStruct* Struct, const TSet<FBindId>& Dependencies, FReverseDependencies* ReverseDependencies)
{
	if (Struct->HasAnyCastFlags(CASTCLASS_UScriptStruct) && HasUnsupportedSerializer(static_cast<const UScriptStruct*>(Struct)))
	{
		UnsupportedStructs.Add(Id, TSet<FBindId>{ Id });
		return;
	}

	if (ReverseDependencies)
	{
		for (FBindId Dependency : Dependencies)
		{
			ReverseDependencies->FindOrAdd(Dependency).Add(Id);
		}
	}
	else
	{
		ComputeUnsupportedStruct(Id, Dependencies);
	}
}

void FStructSupport::ComputeUnsupportedStructs(const FReverseDependencies& ReverseDependencies)
{
	TArray<FBindId> UnsupportedStructsToProcess;
	UnsupportedStructs.GetKeys(UnsupportedStructsToProcess);

	while (!UnsupportedStructsToProcess.IsEmpty())
	{
		const FBindId UnsupportedStruct = UnsupportedStructsToProcess.Pop(EAllowShrinking::No);
		// Copy before touching the map below - FindOrAdd may rehash and invalidate a held reference.
		const TSet<FBindId> UnsupportedDependencies = *UnsupportedStructs.Find(UnsupportedStruct);
		const TSet<FBindId>* DependentIds = ReverseDependencies.Find(UnsupportedStruct);

		if (!DependentIds)
		{
			continue;
		}

		for (FBindId Dependent : *DependentIds)
		{
			TSet<FBindId>& ComputedUnsupportedDependencies = UnsupportedStructs.FindOrAdd(Dependent);
			const int32 PreviousNum = ComputedUnsupportedDependencies.Num();
			ComputedUnsupportedDependencies.Append(UnsupportedDependencies);

			if (ComputedUnsupportedDependencies.Num() != PreviousNum)
			{
				UnsupportedStructsToProcess.Add(Dependent);
			}
		}
	}
}

// FStructSupport accessors for other translation units (the type is only complete in this file).
bool IsUnsupportedStruct(FBindId Id)
{
	return GUE.StructSupport->IsUnsupported(Id);
}

const TSet<FBindId>* FindUnsupportedStructs(FBindId Id)
{
	return GUE.StructSupport->FindUnsupported(Id);
}

bool ShouldSavePartialExports()
{
	check(FCommandLine::IsInitialized());
	static const bool bSavePartialExports = FParse::Param(FCommandLine::Get(), TEXT("savepartialexports"));
	return bSavePartialExports;
}

////////////////////////////////////////////////////////////////////////////////////////////////

static bool BindStructSchema(FBindId Id, const UStruct* Struct, FReverseDependencies* ReverseDependencies)
{
#if DO_CHECK
	checkf(Struct->DebugIsPropertyChainReady() || Struct->GetPackage() == GetTransientPackage(),
		TEXT("Non-transient struct '%s' has not been linked"), *Struct->GetFullName());
#endif

	if (GUE.Schemas.FindStruct(Id))
	{
		return false;
	}

	if (!ShouldBindStructSchema(Struct))
	{
		return false;
	}

	EMemberPresence Occupancy = GetOccupancy(Struct);
	const bool bDense = (Occupancy == EMemberPresence::RequireAll);

	TArray<const UStruct*, TInlineAllocator<8>> StructsToWalk;
	FOptionalDeclId SuperId;
	if (const UStruct* Super = GetSuperToBind(Struct))
	{
		if (bDense)
		{
			// Flatten inheritance chain for dense structs
			for (; Super; Super = GetSuperToBind(Super))
			{
				StructsToWalk.Add(Super);
			}
		}
		else
		{
			SuperId = GUE.Names.IndexDeclId(IndexType(Super));
		}
	}
	StructsToWalk.Add(Struct);

	TSet<FBindId> DirectStructDependencies = BindStructMembers(Id, Occupancy, SuperId, StructsToWalk);

	GUE.DynamicIds.AddStruct(Struct, Id);

	BindMetaStruct(GUE.Names.IndexBindId(IndexMetaType(Struct)), Struct);

	GUE.StructSupport->ClassifyBoundStruct(Id, Struct, DirectStructDependencies, ReverseDependencies);

	return true;
}

bool BindStructSchema(FBindId Id, const UStruct* Struct)
{
	return BindStructSchema(Id, Struct, nullptr);
}

void BindNewStructs(TConstArrayView<const UStruct*> NewStructs, TArray<const UStruct*>& OutBoundStructs)
{
	FReverseDependencies ReverseDependencies;

	for (const UStruct* Struct : NewStructs)
	{
		FType Type = IndexType(Struct);
		FBindId BindId = GUE.Names.IndexBindId(Type);

		// Blueprint compilation can cause non native type to get re-linked.
		// todo: The native condition could be replaced with a check but the current OnNewCompiledInTypes implementation implies the same package can be processed more than once)
		if (GUE.Schemas.FindStruct(BindId) && !Struct->IsNative())
		{
			DropStruct(BindId, Struct);
		}

		if (BindStructSchema(BindId, Struct, &ReverseDependencies))
		{
			OutBoundStructs.Add(Struct);
		}

		GUE.Factories->BindScratch.Reset();
	}

	if (ReverseDependencies.Num())
	{
		GUE.StructSupport->ComputeUnsupportedStructs(ReverseDependencies);
	}

	GUE.Factories->BindScratch.Empty();
}

void BindStructDefaults(FBindId Id, const UStruct* Struct)
{
	// Don't bind CDO defaults, object defaults are passed in from top and objects aren't owned by containers
	if (Struct->HasAnyCastFlags(CASTCLASS_UScriptStruct))
	{
		GUE.Defaults.Bind(Id, static_cast<const UScriptStruct*>(Struct));
	}
}

void BindStruct(FBindId Id, const UStruct* Struct)
{
	if (BindStructSchema(Id, Struct))
	{
		BindStructDefaults(Id, Struct);
	}
}

void DropStruct(FBindId Id, const UStruct* Struct)
{
	// Todo: Drop Defaults, Drop non native inner ids
	if (FOptionalBindId OpId = GUE.DynamicIds.DropStruct(Struct))
	{
		FBindId DynamicId = OpId.Get();
		if (DynamicId != Id)
		{
			UE_LOGFMT(LogNessUObject, Warning, " Dynamic class {BindId} was originally bound as {DynamicId}", GUE.Debug.Print(Id), GUE.Debug.Print(DynamicId));
		}
		// Todo: unbind DynamicId instead of id;
	}
	if (const FSchemaBinding* Schema = GUE.Schemas.FindStruct(Id))
	{
		UE_LOGFMT(LogNessUObject, Verbose, " Dropping loaded dynamic class {BindId}", GUE.Debug.Print(Id));
		UnbindMembers(*Schema, GUE.Schemas.GetDeclaration(Id), Struct);

		GUE.Schemas.DropStruct(Id);
		GUE.Metadatas.DropMetadata(Id);

		if (Struct->HasAnyCastFlags(CASTCLASS_UScriptStruct))
		{
			if (!!GUE.Defaults.Find(Id))
			{
				GUE.Defaults.Drop(Id);
			}
		}
	}
	FBindId MetaId = GUE.Names.IndexBindId(IndexMetaType(Struct));
	if (GUE.Customs.FindStruct(MetaId))
	{
		UE_LOGFMT(LogNessUObject, Verbose, " Dropping meta schema {MetaId}", GUE.Debug.Print(MetaId));
		GUE.Customs.DropStruct(MetaId);
	}

	FBindId DefaultInstanceId = GUE.Names.IndexBindId(IndexStructDefaultInstance(Struct));
	if (GUE.Customs.FindStruct(DefaultInstanceId))
	{
		UE_LOGFMT(LogNessUObject, Verbose, " Dropping default instance schema {DefaultInstanceId}", GUE.Debug.Print(DefaultInstanceId));
		GUE.Customs.DropStruct(DefaultInstanceId);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////

static EPropertyFlags GetPropertiesToSkip(EBindMode Mode)
{
	EPropertyFlags Common = CPF_SkipSerialization | CPF_Deprecated;
	switch (Mode)
	{
	case EBindMode::Source:		return Common | CPF_Transient;
	case EBindMode::Runtime:	return Common | CPF_Transient | CPF_EditorOnly;
	default:					return Common;
	}
}

void SetPropertyBindMode(EBindMode Mode)
{
	GDontBind = GetPropertiesToSkip(Mode);
}

} // namespace UE::Ness
