// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class FText;

namespace UE::MovieRenderPipelineEditor::Private
{
	/** Performs a local render using the queue currently loaded up in the Movie Render Queue editor. Returns true if a render was started, else false. */
	bool PerformLocalRender();

	/** Determines if a local render is currently able to be performed. */
	bool CanPerformLocalRender();

	/**
	 * Logs an error and reports it to the caller. When called from a script, such as Python, the error is raised as a script
	 * error; otherwise it is shown in a modal dialog.
	 */
	void ReportError(const FText& InError);
}
