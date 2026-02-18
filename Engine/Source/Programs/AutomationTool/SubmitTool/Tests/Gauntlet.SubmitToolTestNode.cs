// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using Gauntlet;
using Gauntlet.Report;
using Gauntlet.TestTracking;
using SubmitTool.Automation;
using System;
using System.Collections.Generic;
using System.Linq;
using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Threading;
using System.Threading.Tasks;
using static Gauntlet.RpcLibrary;
using Log = Gauntlet.Log;

namespace SubmitToolTests
{
	public class SubmitToolRPCTests : ApplicationTest
	{
		public new SubmitToolTestContext Context { get { return (SubmitToolTestContext)base.Context; } }

		private readonly List<string> ValidationSuccessStates = new List<string>() { "Valid", "Skipped" };
		private readonly List<string> ValidationFailedStates = new List<string>() { "Failed", "Timeout" };

		private readonly string SubmitToolRpcClient= "SubmitToolRpcClient";

		private RpcTargetRegistry TargetRegistry = new RpcTargetRegistry();

		private bool SubmitToolRPCsReady = false;
		private bool DoneQueuingCases = false;

		private TestCaseQueue<SubmitToolRPCTestCase, TestCaseState> TestCaseQueue = new TestCaseQueue<SubmitToolRPCTestCase, TestCaseState>();

		public SubmitToolRPCTests(ApplicationTestContext InContext) : base(InContext)
		{
			StopTestOnInactivity = true;
			MaxDuration = 30.0f * 60.0f; // 30 minutes
		}

		public override string Name { get { return "SubmitToolRPCTest"; } }

		public override float MaxDuration { protected set; get; }

		public override string GetTestSummary()
		{
			return "SubmitTool Test";
		}

		public override bool StartTest(int Pass, int NumPasses)
		{
			bool Result = base.StartTest(Pass, NumPasses);
			return Result;
		}

		public override bool QueueTestCases()
		{
			if (TargetRegistry.RpcTargets.IsEmpty)
			{
				string ClientIP = "localhost";
				TargetRegistry.AddNewTarget(SubmitToolRpcClient, ClientIP, this.Context.BuildInfo.BasePort, UnrealTargetRole.Client);

				RpcExecutor.Instance.StartListenThread();
			}
			else if (!DoneQueuingCases)
			{
				RpcLibrary.WaitForAllTargetsToGetEndpoints(TargetRegistry.GetAllTargetsOfType(UnrealTargetRole.Client), 60, 10);
				TargetRegistry.UpdateAvailableRpcForAllTargets();

				if (SubmitToolRPCsReady)
				{
					// Add more cases here
					TestCaseQueue.Enqueue(new SubmitToolRPCTestCase(this, TargetRegistry.GetTarget(SubmitToolRpcClient), Phases, SubmitToolRPCs.SetChangelistDescription, new Dictionary<string, object>() { ["Description"] = "Test description #jira nojira" }));
					TestCaseQueue.Enqueue(new SubmitToolRPCTestCase(this, TargetRegistry.GetTarget(SubmitToolRpcClient), Phases, SubmitToolRPCs.RunValidator, new Dictionary<string, object>() { ["ValidatorName"] = "Tag" }));
					TestCaseQueue.Enqueue(new SubmitToolRPCTestCase(this, TargetRegistry.GetTarget(SubmitToolRpcClient), Phases, SubmitToolRPCs.GetValidatorState, new Dictionary<string, object>() { ["ValidatorName"] = "Tag" },
						(SimpleResponse ResponseMessage) =>
						{
							if (ResponseMessage != null && ResponseMessage.Succeeded)
							{
								JsonObject JsonResult = JsonObject.Parse(ResponseMessage.Value);
								string ValidatorState;
								if (JsonResult.TryGetStringField("ValidatorState", out ValidatorState))
								{
									if (ValidationSuccessStates.Contains(ValidatorState))
									{
										return TestCaseState.CompletedSuccess;
									}
									
									if(ValidationFailedStates.Contains(ValidatorState))
									{
										return TestCaseState.CompletedFailure;
									}
								}
							}
							else
							{
								return TestCaseState.CompletedFailure;
							}
							// retry
							return TestCaseState.RetryRpc;
						}));
					TestCaseQueue.Enqueue(new SubmitToolRPCTestCase(this, TargetRegistry.GetTarget(SubmitToolRpcClient), Phases, SubmitToolRPCs.CloseApplication));
					
					DoneQueuingCases = true;
					return true;
				}
				else if (!TargetRegistry.RpcTargets.IsEmpty)
				{
					SimpleResponse RegistrationFinishedResponse = SubmitToolRpcLibrary.Instance.RegistrationFinished(TargetRegistry.GetTarget(SubmitToolRpcClient));
					SubmitToolRPCsReady = SubmitToolRpcLibrary.Instance.GetResponseBoolFieldValue(RegistrationFinishedResponse, "RegistrationFinished");
				}
			}
			return false;
		}

		public static string GetLocalHostIPAddress()
		{
			string LocalIP = UnrealHelpers.GetHostIpAddress();
			if (LocalIP == IPAddress.Loopback.ToString())
			{
				IPAddress LocalNonLoopback =
					UnrealHelpers.GetAllLocalIPv4(NetworkInterfaceType.Ethernet)
					.ToList()
					.Where(IP => IP.AddressFamily == AddressFamily.InterNetwork && IP.GetAddressBytes()[0] != 169 && IP != IPAddress.Loopback)
					.First();
				if (LocalNonLoopback != null)
				{
					LocalIP = LocalNonLoopback.ToString();
				}
			}
			return LocalIP;
		}
		public override void StopTest(StopReason InReason)
		{
			try
			{
				RpcExecutor.Instance.ClearIncomingMessageQueue();
				RpcExecutor.Instance.ShutdownListenThread();

				base.StopTest(InReason);
			}
			catch
			{
				throw;
			}
		}

		protected override bool HasFailedTestCases()
		{
			return TestCaseQueue.HasFailedTests;
		}

		protected override bool IsRunningTestCases()
		{
			return TestCaseQueue.IsRunningTestCases;
		}

		protected override bool TestCasesCompleted()
		{
			return TestCaseQueue.HasCompletedQueuedTests;
		}

		protected override void UpdateTestCases()
		{
			TestCaseQueue.Update();
		}

		public override void TickTestCases()
		{
			TestCaseQueue.TickTestCases();
		}
	}

	public class SubmitToolBuildSource : ApplicationTestsBuildSource
	{
		public new SubmitToolTestExecutorOptions TestExecutorOptions
		{
			get
			{
				return (SubmitToolTestExecutorOptions)base.TestExecutorOptions;
			}
		}

		public SubmitToolBuildSource(SubmitToolTestExecutorOptions InTestExecutorOptions)
			: base(InTestExecutorOptions)
		{
			ApplicationAppName = "SubmitTool";
		}

		public override void UpdateConfiguration()
		{
			AppConfig.CommandLineParams.AddRawCommandline($"-cl={TestExecutorOptions.TestCL}");
			AppConfig.CommandLineParams.AddRawCommandline("-test-mode");
			AppConfig.CommandLineParams.AddRawCommandline($"-abslog=SubmitToolRPCTests.log");

			if (TestExecutorOptions.Sleep > 0)
			{
				AppConfig.CommandLineParams.AddRawCommandline(string.Format("--sleep={0}", TestExecutorOptions.Sleep));
			}
			if (TestExecutorOptions.AttachToDebugger)
			{
				AppConfig.CommandLineParams.AddRawCommandline("--attach-to-debugger");
			}

			ApplyRpcCommandLineParams(AppConfig);
		}

		private void ApplyRpcCommandLineParams(UnrealAppConfig AppConfig)
		{
			AppConfig.CommandLineParams.Add("rpcport", BasePort);
			AppConfig.CommandLineParams.Add("externalrpclistenaddress", RpcExecutor.GetListenAddressAndPort());
			AppConfig.CommandLineParams.Add("rpcsenderid", "SubmitToolRpcClient");

			AppConfig.CommandLineParams.Add("ini:Engine:[HTTPServer.Listeners]:DefaultBindAddress", "any");
			AppConfig.CommandLineParams.Add("ini:Engine:[HTTPServer.Listeners]:DefaultReuseAddressAndPort", true);

			AppConfig.CommandLineParams.Add("logcmds", "LogSockets VeryVerbose,LogHttpServerModule VeryVerbose");

			AppConfig.CommandLineParams.Add("DisableSSLCertificatePinning");
		}
	}

	public class SubmitToolTestContext : ApplicationTestContext
	{
		public new SubmitToolTestExecutorOptions Options
		{
			get
			{
				return (SubmitToolTestExecutorOptions)base.Options;
			}
		}

		public SubmitToolTestContext(ApplicationTestsBuildSource InBuildInfo, ApplicationTestRoleContext InRoleContext, SubmitToolTestExecutorOptions InOptions, int InPerTestTimeout = 0)
			: base(InBuildInfo, InRoleContext, InOptions, InPerTestTimeout)
		{
		}
	}

	public class SubmitToolTestExecutorOptions : ApplicationTestExecutorOptions
	{
		public int TestCL = 0;
		public SubmitToolTestExecutorOptions() : base()
		{
		}
	}
	internal class TestCaseState
	{
		public const string Init = "Init";
		public const string CallRpc = "CallRpc";
		public const string RetryRpc = "RetryRpc";
		public const string InProgress = "InProgress";
		public const string CompletedSuccess = "CompletedSuccess";
		public const string CompletedFailure = "CompletedFailure";
		public const string Finished = "Finished";
		public const string CompletedTimeout = "CompletedTimeout";
	}

	public enum SubmitToolRPCs
	{
		SetChangelistDescription,
		RunValidator,
		GetValidatorState,
		CloseApplication
	}

	public class SubmitToolRPCTestCase : BaseTestCase, IPhaseDataHandler
	{
		private ApplicationTest ParentTest;
		private RpcTarget RPCTarget;
		private SubmitToolRPCs RPCToRun;
		private Dictionary<string, object> RPCArgs;
		private Func<SimpleResponse, string> ResponseCheckerFunc;
		private bool RPCSucceeded = false;

		private string CurrentState = TestCaseState.Init;

		private DateTime TestCaseStarted;
		private int MaxTimetoutMinutes = 10;

		private int NumRetry = 0;
		private int MaxRetry = 10;

		PhaseQueue Phases;

		public SubmitToolRPCTestCase(ApplicationTest InParentTest, RpcTarget InRPCTarget, PhaseQueue InPhases, SubmitToolRPCs InRPCToRun, Dictionary<string, object> InRPCArgs = null, Func<SimpleResponse, string> InResponseCheckerFunc = null)
		{
			RPCTarget = InRPCTarget;
			RPCToRun = InRPCToRun;
			RPCArgs = InRPCArgs;
			ResponseCheckerFunc = InResponseCheckerFunc;
		
			ParentTest = InParentTest;
			Phases = InPhases;

			Phases.Start(Enum.GetName(typeof(SubmitToolRPCs), RPCToRun), this);

			TestCaseStarted = DateTime.UtcNow;
		}

		public void OnAddToReport(HordeReport.AutomatedTestSessionData.TestPhase ReportedPhase)
		{
			ReportedPhase.SetTiming(TestCaseStarted, (float)(DateTime.UtcNow - TestCaseStarted).TotalSeconds);

			ReportedPhase.AddTags([TestTag.RPC]);

			switch (GetTestResult())
			{
				case TestResult.TimedOut:
				case TestResult.Failed:
					{
						ReportedPhase.SetOutcome(HordeReport.AutomatedTestSessionData.TestPhaseOutcome.Failed);
						break;
					}
				case TestResult.Passed:
					{
						ReportedPhase.SetOutcome(HordeReport.AutomatedTestSessionData.TestPhaseOutcome.Success);
						break;
					}
				default:
					{
						ReportedPhase.SetOutcome(HordeReport.AutomatedTestSessionData.TestPhaseOutcome.Unknown);
						break;
					}
			}
		}

		public override void TickTestCase()
		{
			ProcessParentTestEvents();

			CheckForTimeout();

			switch (CurrentState)
			{
				case TestCaseState.Init:
					CurrentState = TestCaseState.CallRpc;
					LogState();
					break;
				case TestCaseState.RetryRpc:
				case TestCaseState.CallRpc:
					if (CurrentState == TestCaseState.RetryRpc)
					{
						Thread.Sleep(5000);
						NumRetry++;
						if (NumRetry == MaxRetry)
						{
							Log.Error("RPC retry max limit reached.");
							CurrentState = TestCaseState.CompletedTimeout;
							break;
						}
					}

					CurrentState = TestCaseState.InProgress;
					LogState();

					Task.Run(() =>
					{
						SimpleResponse Response = null;

						switch (RPCToRun)
						{
							case SubmitToolRPCs.SetChangelistDescription:
								Response = SubmitToolRpcLibrary.Instance.SetChangelistDescription(RPCTarget, RPCArgs);
								break;
							case SubmitToolRPCs.RunValidator:
								Response = SubmitToolRpcLibrary.Instance.RunValidator(RPCTarget, RPCArgs);
								break;
							case SubmitToolRPCs.GetValidatorState:
								Response = SubmitToolRpcLibrary.Instance.GetValidatorState(RPCTarget, RPCArgs);
								break;
							case SubmitToolRPCs.CloseApplication:
								Response = SubmitToolRpcLibrary.Instance.CloseApplication(RPCTarget);
								break;
						}

						RPCSucceeded = Response.Succeeded;

						if (ResponseCheckerFunc != null)
						{
							CurrentState = ResponseCheckerFunc.Invoke(Response);
							LogState();
						}
						else if (Response != null)
						{
							if (Response.Succeeded)
							{
								CurrentState = TestCaseState.CompletedSuccess;
								LogState();
							}
							else
							{
								CurrentState = TestCaseState.CompletedFailure;
								LogState();
							}
						}
					});
					break;
				case TestCaseState.CompletedTimeout:
				case TestCaseState.CompletedSuccess:
				case TestCaseState.CompletedFailure:
					CurrentState = TestCaseState.Finished;
					LogState();
					Phases.Get(Enum.GetName(typeof(SubmitToolRPCs), RPCToRun))?.End();
					break;
			}
		}

		private void CheckForTimeout()
		{
			if (DateTime.UtcNow - TestCaseStarted > TimeSpan.FromMinutes(MaxTimetoutMinutes))
			{
				CurrentState = TestCaseState.CompletedTimeout;
				LogState();
			}
		}

		private void ProcessParentTestEvents()
		{
			var CurrentEvents = ParentTest.GetLoggedEvents();
			foreach (UnrealTestEvent Event in CurrentEvents)
			{
				Phases.Get(Enum.GetName(typeof(SubmitToolRPCs), RPCToRun))?.AddEvent(ConvertToLogLevel(Event.Severity), Event.Summary);
			}
		}

		private Microsoft.Extensions.Logging.LogLevel ConvertToLogLevel(EventSeverity InSeverity)
		{
			switch (InSeverity)
			{
				case EventSeverity.Info:
					return Microsoft.Extensions.Logging.LogLevel.Information;
				case EventSeverity.Warning:
					return Microsoft.Extensions.Logging.LogLevel.Warning;
				case EventSeverity.Error:
					return Microsoft.Extensions.Logging.LogLevel.Error;
				case EventSeverity.Fatal:
					return Microsoft.Extensions.Logging.LogLevel.Critical;
			}

			return Microsoft.Extensions.Logging.LogLevel.None;
		}

		public override TestResult GetTestResult()
		{
			return CurrentState == TestCaseState.CompletedTimeout ? TestResult.TimedOut : (RPCSucceeded ? TestResult.Passed : TestResult.Failed);
		}

		public override string GetTestStatus()
		{
			return CurrentState;
		}

		public override bool HasFinished()
		{
			return CurrentState == TestCaseState.Finished;
		}
	}
}
