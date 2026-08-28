// Copyright Epic Games, Inc. All Rights Reserved.

using System;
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
		public static void NotifyAll(ITestReport Report, ITestNode TestNode, TestResult Result,
			string JsonReportPath, string TestDataKey, RoleReportData RoleData)
		{
			try
			{
				ITestSessionReportSink[] Sinks = Utils.InterfaceHelpers.FindImplementations<ITestSessionReportSink>(true).ToArray();
				if (Sinks.Length == 0)
				{
					return;
				}

				// The interface promises sinks a non-null Report.
				if (Report == null && TestNode != null && RoleData != null)
				{
					Report = new MinimalHordeReportGenerator(RoleData).GenerateReport(TestDataKey, TestNode, null);
				}

				if (Report == null)
				{
					return;
				}

				TestSessionReportContext Context = new TestSessionReportContext()
				{
					Report = Report,
					Result = Result,
					JsonReportPath = JsonReportPath
				};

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
			catch (Exception Ex)
			{
				Log.Warning("Failed to notify test session report sinks: {Exception}", Ex);
			}
		}
	}
}
