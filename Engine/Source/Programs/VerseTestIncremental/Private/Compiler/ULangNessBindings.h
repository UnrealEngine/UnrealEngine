// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Lets Ness save the uLang types that describe a package, where they are defined.

#include "Compiler/ULangNessContainerBindings.h"
#include "Compiler/Inc/CompilerPasses/VerseDialect.h"
#include "Compiler/Inc/SourceProject/PackageRole.h"
#include "Compiler/Inc/SourceProject/SourceProject.h"
#include "Compiler/Inc/SourceProject/SourceProjectWriter.h"
#include "Compiler/Inc/SourceProject/VerseScope.h"

// Ness finds a type's reflection in the type's namespace.
namespace VerseInc
{
NESS_REFLECT_ENUM(VerseInc, EVerseScope, PublicAPI, InternalAPI, PublicUser, InternalUser);
NESS_REFLECT_ENUM(VerseInc, EVerseDialect, Standard, BPVerse);
NESS_REFLECT_ENUM(VerseInc, EPackageRole, Source, External, GeneralCompatConstraint, PersistenceCompatConstraint, PersistenceSoftCompatConstraint);
NESS_REFLECT_ENUM(VerseInc, EAssetAccessSpecifier, Private, EpicInternal);

// The reflection macro needs an unqualified name.
// A member added to the settings has to be added to the list below, or it is not saved.
using SPackageSettings = CSourcePackage::SSettings;
NESS_REFLECT_STRUCT(VerseInc, SPackageSettings, void,
	_VersePath,
	_VerseScope,
	_Dialect,
	_Role,
	_VerseVersion,
	_UploadedAtFNVersion,
	_bTreatModulesAsImplicit,
	_DependencyPackages,
	_VniDestDir,
	_bAllowExperimental,
	_bEnableSceneGraph,
	_bEnableSceneGraphAnimation,
	_bEnableSkeletalMeshAsComponent,
	_bEnableAssetRedirectorReflection,
	_DefaultAssetAccessSpecifier,
	_AdditionalScopedAccessPaths,
	_bDefsInClassesInAssetManifests,
	_bEnableVNI,
	_RootModuleScopes);

NESS_REFLECT_STRUCT(VerseInc, SPackageDesc, void, _Name, _PublicName, _DirPath, _FilePaths, _Settings);
} // namespace VerseInc
