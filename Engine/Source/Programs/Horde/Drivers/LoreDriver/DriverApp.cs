// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.Horde.Utilities;
using JobDriver.Execution;
using JobDriver.Utility;
using LoreDriver.Execution;
using Microsoft.Extensions.DependencyInjection;
using OpenTelemetry.Logs;
using OpenTelemetry.Trace;

namespace LoreDriver
{
	class DriverApp
	{
		public static async Task<int> Main(string[] args)
		{
			Console.WriteLine("LOREDRIVER: Startup");

			// Read the -Task argument from the environment variable (set by HordeAgent)
			string? taskArg = HordeEnvVars.JobDriverTaskArg;
			if (!String.IsNullOrEmpty(taskArg))
			{
				Array.Resize(ref args, args.Length + 1);
				args[^1] = taskArg;
				Environment.SetEnvironmentVariable(HordeEnvKeys.JobDriverTaskArg, null);
			}

			IServiceCollection services = new ServiceCollection();

			// Register all the services from the regular driver
			JobDriver.DriverApp.RegisterServices(services);

			// Register Lore-specific services
			services.AddSingleton<IWorkspaceMaterializerFactory, LoreMaterializerFactory>();
			services.AddSingleton<IJobExecutorFactory, LoreExecutorFactory>();
			services.AddSingleton<IJobExecutorFactory, ScriptExecutorFactory>();

			int exitCode;
			await using (ServiceProvider serviceProvider = services.BuildServiceProvider())
			{
				exitCode = await CommandHost.RunAsync(new CommandLineArguments(args), serviceProvider, null);

				// LoreDriver execution is often short-lived so ensure any outstanding telemetry is flushed before exit.
				// Each provider gets its own 5s budget but they run concurrently to keep total shutdown latency bounded.
				TracerProvider? tracerProvider = serviceProvider.GetService<TracerProvider>();
				LoggerProvider? loggerProvider = serviceProvider.GetService<LoggerProvider>();
				JobStepLoggerFactory? stepLoggerFactory = serviceProvider.GetService<JobStepLoggerFactory>();

				await Task.WhenAll(
					Task.Run(() => tracerProvider?.ForceFlush(5000)),
					Task.Run(() => loggerProvider?.ForceFlush(5000)),
					Task.Run(() => stepLoggerFactory?.OtelLoggerProvider?.ForceFlush(5000)));
			}

			Console.WriteLine("LOREDRIVER: Shutdown ({0})", exitCode);
			return exitCode;
		}
	}
}
