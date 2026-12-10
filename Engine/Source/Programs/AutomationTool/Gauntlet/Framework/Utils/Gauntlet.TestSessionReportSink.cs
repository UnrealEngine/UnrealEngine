// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;

namespace Gauntlet
{
	/// <summary>
	/// What a sink receives when a test session finishes.
	/// </summary>
	public class TestSessionReportContext
	{
		/// <summary>The session report. Never null.</summary>
		public ITestReport Report { get; set; }

		public TestResult Result { get; set; }

		/// <summary>Path to the json report the session was built from, if there was one.</summary>
		public string JsonReportPath { get; set; }

		/// <summary>The node that ran the session. May be null.</summary>
		public ITestNode TestNode { get; set; }

		/// <summary>The Horde test data key the session was reported under, if any.</summary>
		public string TestDataKey { get; set; }

		/// <summary>Role data for the session, when the caller had it to hand. May be null.</summary>
		public RoleReportData RoleData { get; set; }

		/// <summary>The session's Gauntlet artifact directory, when the caller had it. May be null.</summary>
		public string ArtifactPath { get; set; }

		/// <summary>Where each role actually wrote, before archiving. Never null; may be empty.</summary>
		public IReadOnlyList<string> RoleOutputPaths { get; set; } = Array.Empty<string>();

		/// <summary>
		/// True when Report was invented by MinimalHordeReportGenerator because the node produced none rather than built from a real test pass.
		/// </summary>
		public bool ReportWasSynthesized { get; set; }
	}

	/// <summary>
	/// Receives a finished test session so a project can forward it to its own analytics.
	///
	/// Implementations are found by scanning the compiled script assemblies, so they need a
	/// parameterless constructor. A sink that throws is logged and skipped. Report is never null.
	/// </summary>
	public interface ITestSessionReportSink
	{
		void ReportTestSession(TestSessionReportContext Context);
	}

	/// <summary>
	/// Hands a finished session to every sink. Nothing here may fail a test run, so the guard covers
	/// discovery too: that loads types from every script assembly and constructs each sink, either of
	/// which can throw in a project the engine knows nothing about.
	/// </summary>
	public static class TestSessionReportSinks
	{
		/// <summary>
		/// Notifies all sinks, building the context only when there is at least one sink and the session is not about to be retried,
		/// so a project with no sinks pays nothing and logs nothing.
		/// </summary>
		/// <param name="Result">The end result of the test.</param>
		/// <param name="CreateContext">Builds the information for the sinks to ingest.</param>
		public static void NotifyAll(TestResult Result, Func<TestSessionReportContext> CreateContext)
		{
			try
			{
				if (Result == TestResult.WantRetry || CreateContext == null)
				{
					return;
				}

				ITestSessionReportSink[] Sinks = FindSinks();
				if (Sinks.Length == 0)
				{
					return;
				}

				TestSessionReportContext Context = CreateContext();
				if (Context != null)
				{
					Notify(Sinks, Context);
				}
			}
			catch (Exception Ex)
			{
				Log.Warning("Failed to notify test session report sinks: {Exception}", Ex);
			}
		}

		public static void NotifyAll(ITestReport Report, ITestNode TestNode, TestResult Result,
			string JsonReportPath, string TestDataKey, RoleReportData RoleData)
		{
			NotifyAll(Result, () => new TestSessionReportContext()
			{
				Report = Report,
				Result = Result,
				JsonReportPath = JsonReportPath,
				TestNode = TestNode,
				TestDataKey = TestDataKey,
				RoleData = RoleData
			});
		}

		private static ITestSessionReportSink[] FindSinks()
		{
			return Utils.InterfaceHelpers.FindImplementations<ITestSessionReportSink>(true).ToArray();
		}

		private static void Notify(ITestSessionReportSink[] Sinks, TestSessionReportContext Context)
		{
			// The interface promises sinks a non-null Report.
			if (Context.Report == null && Context.TestNode != null && Context.RoleData != null)
			{
				Context.Report = new MinimalHordeReportGenerator(Context.RoleData)
					.GenerateReport(Context.TestDataKey, Context.TestNode, null);
				Context.ReportWasSynthesized = Context.Report != null;
			}

			if (Context.Report == null)
			{
				return;
			}

			Context.RoleOutputPaths = (Context.RoleOutputPaths ?? Array.Empty<string>())
				.Where(Path => !string.IsNullOrEmpty(Path))
				.Distinct(StringComparer.OrdinalIgnoreCase)
				.ToArray();

			foreach (ITestSessionReportSink Sink in Sinks)
			{
				try
				{
					Sink.ReportTestSession(Context);
				}
				catch (Exception Ex)
				{
					Log.Warning("Test session report sink {Name} failed: {Exception}", Sink.GetType().Name, Ex);
				}
			}
		}
	}
}
