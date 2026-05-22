// Copyright Epic Games, Inc. All Rights Reserved.
// Shared between UnrealAndroidFileToolSA, UnrealIOSFileToolSA, UnrealMobileFileToolSA.
// Linked via <Compile Include> in each SA csproj.
#nullable enable

using System.Collections.Generic;
using System.Text;

namespace AutomationTool
{
	/// <summary>Outcome of a single Diagnose() subtest. PASS = ran OK; WARN = ran but
	/// result flags an issue (e.g. v101 server, low free space); FAIL = subtest itself
	/// failed.</summary>
	public enum DiagnosisStatus
	{
		Pass,
		Warn,
		Fail,
	}

	/// <summary>A single subtest result inside a DiagnosisReport.</summary>
	public sealed record DiagnosisStep(string Name, DiagnosisStatus Status, string Detail);

	/// <summary>Structured result from a client's Diagnose() self-test.</summary>
	public sealed record DiagnosisReport(
		string Device,
		string Address,
		bool OverallPass,
		IReadOnlyList<DiagnosisStep> Steps
	);

	/// <summary>Helpers for rendering a DiagnosisReport. Implementation lives here so
	/// both Android and iOS clients can share the same output format.</summary>
	public static class DiagnosisFormatter
	{
		public static string Format(DiagnosisReport Report)
		{
			var Sb = new StringBuilder();
			Sb.AppendLine($"Diagnosis for device {Report.Device} @ {Report.Address}: {(Report.OverallPass ? "PASS" : "FAIL")}");
			foreach (var Step in Report.Steps)
			{
				Sb.AppendLine($"  [{Step.Status}] {Step.Name}: {Step.Detail}");
			}
			return Sb.ToString();
		}
	}
}
