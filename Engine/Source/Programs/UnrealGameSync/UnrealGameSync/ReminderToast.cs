// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Runtime.InteropServices;
using System.Security;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using Microsoft.Extensions.Logging;
using Microsoft.Win32;
using Windows.Data.Xml.Dom;
using Windows.UI.Notifications;

namespace UnrealGameSync
{
	/// <summary>
	/// A Windows notification that stays on screen until the user clicks a button or closes it. Clicks are only reported while this process
	/// runs (there's no COM activator), so it's removed when disposed. Events are raised on the thread that created it.
	/// </summary>
	sealed class ReminderToast : IDisposable
	{
		const string AppId = "UnrealGameSync";
		const string Group = "UnrealGameSync";

		readonly string _tag;
		readonly SynchronizationContext _context;
		readonly ILogger _logger;
		ToastNotification? _toast;

		/// <summary>
		/// A button was clicked, with its argument; the body of the notification counts as <see cref="Closed"/>
		/// </summary>
		public event Action<string>? ButtonClicked;

		/// <summary>
		/// The user closed the notification
		/// </summary>
		public event Action? Closed;

		/// <param name="key">Identifies the notification: one per key is shown, and one left by an earlier process is removed</param>
		/// <param name="logger">Logger</param>
		public ReminderToast(string key, ILogger logger)
		{
			_tag = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(key.ToUpperInvariant())))[..16];
			_context = SynchronizationContext.Current ?? new SynchronizationContext();
			_logger = logger;
			Remove();
		}

		public bool IsShown => _toast != null;

		/// <summary>
		/// Shows the notification, replacing the one shown before. Returns false if Windows can't show it.
		/// </summary>
		/// <param name="title">First line, in bold</param>
		/// <param name="message">The text under the title</param>
		/// <param name="attribution">Small text under the message, eg. which workspace it's about</param>
		/// <param name="buttons">Each button's label and the argument <see cref="ButtonClicked"/> reports for it</param>
		public bool Show(string title, string message, string? attribution, IEnumerable<(string Label, string Argument)> buttons)
		{
			Hide();
			try
			{
				using (RegistryKey key = Registry.CurrentUser.CreateSubKey($@"Software\Classes\AppUserModelId\{AppId}"))
				{
					key.SetValue("DisplayName", "UnrealGameSync");
				}

				StringBuilder xml = new StringBuilder();
				xml.Append("<toast scenario=\"reminder\" launch=\"\"><visual><binding template=\"ToastGeneric\">");
				string? logo = GetLogoFile();
				if (logo != null)
				{
					xml.Append($"<image placement=\"appLogoOverride\" src=\"{SecurityElement.Escape(new Uri(logo).AbsoluteUri)}\"/>");
				}
				xml.Append($"<text>{SecurityElement.Escape(title)}</text>");
				xml.Append($"<text>{SecurityElement.Escape(message)}</text>");
				if (attribution != null)
				{
					xml.Append($"<text placement=\"attribution\">{SecurityElement.Escape(attribution)}</text>");
				}
				xml.Append("</binding></visual><actions>");
				foreach ((string label, string argument) in buttons)
				{
					xml.Append($"<action content=\"{SecurityElement.Escape(label)}\" arguments=\"{SecurityElement.Escape(argument)}\"/>");
				}
				xml.Append("</actions></toast>");

				XmlDocument document = new XmlDocument();
				document.LoadXml(xml.ToString());
				ToastNotification toast = new ToastNotification(document) { Tag = _tag, Group = Group };
				toast.Activated += (s, e) => Post(toast, () =>
				{
					string argument = (e as ToastActivatedEventArgs)?.Arguments ?? "";
					if (argument.Length > 0)
					{
						ButtonClicked?.Invoke(argument);
					}
					else
					{
						Closed?.Invoke();
					}
				});
				toast.Dismissed += (s, e) =>
				{
					// TimedOut: moved to the notification center, where it can still be clicked
					if (e.Reason == ToastDismissalReason.UserCanceled)
					{
						Post(toast, () => Closed?.Invoke());
					}
				};
				toast.Failed += (s, e) => Post(toast, () => _logger.LogWarning("Couldn't show the notification: {Message}", e.ErrorCode?.Message));
				ToastNotificationManager.CreateToastNotifier(AppId).Show(toast);
				_toast = toast;
				return true;
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Couldn't show the notification: {Message}", ex.Message);
				return false;
			}
		}

		// Notifications only take images from files: the app's icon, written to the temp folder
		string? GetLogoFile()
		{
			FileInfo file = new FileInfo(Path.Combine(Path.GetTempPath(), "UnrealGameSync-Notification.png"));
			try
			{
				if (!file.Exists)
				{
					using Icon icon = new Icon(Properties.Resources.Icon, 64, 64);
					using Bitmap bitmap = icon.ToBitmap();
					bitmap.Save(file.FullName, ImageFormat.Png);
				}
				return file.FullName;
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ExternalException)
			{
				_logger.LogDebug(ex, "Couldn't write the notification's logo: {Message}", ex.Message);
				return null;
			}
		}

		// On the creating thread, for the notification still shown
		void Post(ToastNotification toast, Action action)
		{
			_context.Post(_ =>
			{
				if (ReferenceEquals(_toast, toast))
				{
					_toast = null;
					action();
				}
			}, null);
		}

		public void Hide()
		{
			if (_toast != null)
			{
				_toast = null;
				Remove();
			}
		}

		void Remove()
		{
			try
			{
				ToastNotificationManager.History.Remove(_tag, Group, AppId);
			}
			catch (Exception ex)
			{
				_logger.LogDebug(ex, "Couldn't remove the notification: {Message}", ex.Message);
			}
		}

		public void Dispose() => Hide();
	}
}
