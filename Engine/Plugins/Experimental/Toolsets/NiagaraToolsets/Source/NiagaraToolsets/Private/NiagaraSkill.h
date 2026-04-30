// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ToolsetRegistry/AgentSkill.h"

#include "NiagaraSkill.generated.h"

// Hard-coded Niagara skills. Each class's Description and Instructions (source of truth
// for what the skill covers and when to consult it) are set in its constructor in NiagaraSkill.cpp.
// Toolset bindings are set via Toolsets.Add(...) in the same constructor.

// =============================================================================
// Foundational
// =============================================================================

UCLASS()
class UNiagaraFundamentalsSkill : public UAgentSkill
{
	GENERATED_BODY()
public:
	UNiagaraFundamentalsSkill();
};

// =============================================================================
// Workflows -- multi-phase procedures with present-and-wait gates
// =============================================================================

UCLASS()
class UNiagaraTemplateWorkflowSkill : public UAgentSkill
{
	GENERATED_BODY()
public:
	UNiagaraTemplateWorkflowSkill();
};

UCLASS()
class UNiagaraSystemCleanupSkill : public UAgentSkill
{
	GENERATED_BODY()
public:
	UNiagaraSystemCleanupSkill();
};

// =============================================================================
// Cross-cutting -- Skills covering broader topics involving one or more other engine Subsystems, including Niagara.
// =============================================================================

UCLASS()
class UNiagaraPerformanceSkill : public UAgentSkill
{
	GENERATED_BODY()
public:
	UNiagaraPerformanceSkill();
};

// =============================================================================
// Interop -- bridges between Niagara and other systems
// =============================================================================

UCLASS()
class UNiagaraBlueprintInteropSkill : public UAgentSkill
{
	GENERATED_BODY()
public:
	UNiagaraBlueprintInteropSkill();
};

// =============================================================================
// Toolset overviews -- one per Niagara toolset
// =============================================================================

UCLASS()
class UNiagaraToolsetSkill_Info : public UAgentSkill
{
	GENERATED_BODY()
public:
	UNiagaraToolsetSkill_Info();
};

UCLASS()
class UNiagaraToolsetSkill_System : public UAgentSkill
{
	GENERATED_BODY()
public:
	UNiagaraToolsetSkill_System();
};

UCLASS()
class UNiagaraToolsetSkill_Blueprint : public UAgentSkill
{
	GENERATED_BODY()
public:
	UNiagaraToolsetSkill_Blueprint();
};

UCLASS()
class UNiagaraToolsetSkill_Component : public UAgentSkill
{
	GENERATED_BODY()
public:
	UNiagaraToolsetSkill_Component();
};

// =============================================================================
// Topical (System toolset) -- triggered by what the user is building or setting
// =============================================================================

UCLASS()
class UNiagaraScaleReferenceSkill : public UAgentSkill
{
	GENERATED_BODY()
public:
	UNiagaraScaleReferenceSkill();
};

UCLASS()
class UNiagaraRendererSetupSkill : public UAgentSkill
{
	GENERATED_BODY()
public:
	UNiagaraRendererSetupSkill();
};

UCLASS()
class UNiagaraHLSLSkill : public UAgentSkill
{
	GENERATED_BODY()
public:
	UNiagaraHLSLSkill();
};

UCLASS()
class UNiagaraCoordinateSpacesSkill : public UAgentSkill
{
	GENERATED_BODY()
public:
	UNiagaraCoordinateSpacesSkill();
};

UCLASS()
class UNiagaraLeaderTrailSkill : public UAgentSkill
{
	GENERATED_BODY()
public:
	UNiagaraLeaderTrailSkill();
};
