// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TagSearchCriteria.h"

#include "Simulation.Tags.tag_search_sort_type.gen.ipp"
#include "Simulation.Tags.tag_search_criteria.gen.ipp"

// tag_search_criteria is a deprecated, plain data holder. Its fields are read directly by the deprecated
// GetCreativeObjectsWithTags lookup; there is no native query-subsystem bridge anymore.
