// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Dev-only test scaffolding for the survey feature. Adds Window-menu entries that present a survey
// (an embedded sample, so it works offline without a live Polaris backend or user token). This is a
// testing aid only - to be gated out of shipping editors later; the core survey code does not depend
// on it.
namespace SurveyTestMenu
{
	/** Register the "Display Survey" Window-menu entries. Call once on module startup. */
	void Register();
}
