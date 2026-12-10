// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Threading.Tasks;
using Microsoft.Extensions.Hosting;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.Tests.Functional
{
	/// <summary>Owns test hosts through setup, assertions and fixture cleanup, including failed initialization.</summary>
	public abstract class FunctionalTestBase
	{
		private readonly List<IHost> _hosts = new List<IHost>();

		/// <summary>Registers a host before it is started so failed startup is cleaned up too.</summary>
		protected IHost TrackHost(IHost host)
		{
			_hosts.Add(host);
			return host;
		}

		/// <summary>MSTest runs base cleanup after the derived fixture has finished using its services.</summary>
		[TestCleanup]
		public async Task CleanupHostsAsync()
		{
			List<Exception> failures = new List<Exception>();
			while (_hosts.Count > 0)
			{
				IHost host = _hosts[_hosts.Count - 1];
				_hosts.RemoveAt(_hosts.Count - 1);
				try
				{
					try
					{
						await host.StopAsync();
					}
					finally
					{
						if (host is IAsyncDisposable asyncHost)
						{
							await asyncHost.DisposeAsync();
						}
						else
						{
							host.Dispose();
						}
					}
				}
				catch (Exception exception)
				{
					failures.Add(exception);
				}
			}

			if (failures.Count > 0)
			{
				throw new AggregateException("Failed to stop or dispose test hosts.", failures);
			}
		}
	}
}
