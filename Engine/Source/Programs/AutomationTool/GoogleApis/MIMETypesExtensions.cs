// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace DriveHelper;

public static class MIMETypesExtensions
{
	/// <summary>
	/// Returns the properly formatted MIME Type string as opposed to a string that matches the enum value's name.
	/// For example: An argument of 'MIMETypes.PlainText' returns "text/plain".
	/// </summary>
	public static string ToMimeString(this MIMETypes Type)
	{
		switch (Type)
		{
			case MIMETypes.Audio:
				return "application/vnd.google-apps.audio";
			case MIMETypes.Photo:
				return "application/vnd.google-apps.photo";
			case MIMETypes.Video:
				return "application/vnd.google-apps.video";
			case MIMETypes.Unknown:
				return "application/vnd.google-apps.unknown";
			case MIMETypes.GoogleAppScripts:
				return "application/vnd.google-apps.script";
			case MIMETypes.GoogleDocs:
				return "application/vnd.google-apps.document";
			case MIMETypes.GoogleDrawing:
				return "application/vnd.google-apps.drawing";
			case MIMETypes.GoogleForms:
				return "application/vnd.google-apps.form";
			case MIMETypes.GoogleFusionTables:
				return "application/vnd.google-apps.fusiontable";
			case MIMETypes.GoogleMyMaps:
				return "application/vnd.google-apps.map";
			case MIMETypes.GoogleSites:
				return "application/vnd.google-apps.site";
			case MIMETypes.GoogleSlides:
				return "application/vnd.google-apps.presentation";
			case MIMETypes.GoogleSheets:
				return "application/vnd.google-apps.spreadsheet";
			case MIMETypes.GoogleDriveFile:
				return "application/vnd.google-apps.file";
			case MIMETypes.GoogleDriveFolder:
				return "application/vnd.google-apps.folder";
			case MIMETypes.ThirdPartyShortcut:
				return "application/vnd.google-apps.drive-sdk";
			case MIMETypes.MSExcel_XLS:
				return "application/vnd.ms-excel";
			case MIMETypes.MSExcel_XLSX:
				return "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet";
			case MIMETypes.MSPowerPoint:
				return "application/vnd.openxmlformats-officedocument.presentationml.presentation";
			case MIMETypes.MSWord_DOC:
				return "application/msword";
			case MIMETypes.MSWord_DOCX:
				return "application/vnd.openxmlformats-officedocument.wordprocessingml.document";
			case MIMETypes.OpenOfficeDoc:
				return "application/vnd.oasis.opendocument.text";
			case MIMETypes.OpenOfficePresentation:
				return "application/vnd.oasis.opendocument.presentation";
			case MIMETypes.OpenOfficeSheet:
				return "application/x-vnd.oasis.opendocument.spreadsheet";
			case MIMETypes.PlainText:
				return "text/plain";
			case MIMETypes.RichText:
				return "application/rtf";
			case MIMETypes.HTML:
				return "text/html";
			case MIMETypes.ZippedHTML:
				return "application/zip";
			case MIMETypes.XML:
				return "text/xml";
			case MIMETypes.JS:
				return "text/js";
			case MIMETypes.PHP:
				return "application/x-httpd-php";
			case MIMETypes.PDF:
				return "application/pdf";
			case MIMETypes.EPUB:
				return "application/epub+zip";
			case MIMETypes.CSV:
				return "text/csv";
			case MIMETypes.TSV:
				return "text/tab-separated-values";
			case MIMETypes.JPEG:
				return "image/jpeg";
			case MIMETypes.PNG:
				return "image/png";
			case MIMETypes.SVG:
				return "image/svg+xml";
			case MIMETypes.GIF:
				return "image/gif";
			case MIMETypes.BMP:
				return "image/bmp";
			case MIMETypes.ZIP:
				return "application/zip";
			case MIMETypes.RAR:
				return "application/rar";
			case MIMETypes.TAR:
				return "application/tar";
			case MIMETypes.ARJ:
				return "application/arj";
			case MIMETypes.CAB:
				return "application/cab";
			case MIMETypes.MP3:
				return "audio/mpeg";
			case MIMETypes.BinaryDefault:
				return "application/octet-stream";
			default:
				Log.Logger.LogError("Called ToString() on an unsupported MIME type! Did you forget to add a return case when adding a new type?");
				return "";
		}
	}
}
