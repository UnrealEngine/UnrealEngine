// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace DriveHelper;

/// <summary>
/// File formats that we support. These are used with a ToString() to get the actual MIME Type string used in our API calls.
/// Note: The MIME Types for some of these support a conversion to Google Docs and may not be the "pure" types. For example: CSV will only recognize the first sheet of a given spreadsheet.
/// In many cases, it may be safer to use either PlainText or BinaryDefault rather than your specific format to ensure that the file is uploaded correctly.
/// <para>If you wish to add a new type, also add a return case to the ToString() function below.</para>
/// </summary>
public enum MIMETypes
{
	Audio,
	Photo,
	Video,
	Unknown,
	GoogleAppScripts,
	GoogleDocs,
	GoogleDrawing,
	GoogleForms,
	GoogleFusionTables,
	GoogleMyMaps,
	GoogleSites,
	GoogleSlides,
	GoogleSheets,
	GoogleDriveFile,
	GoogleDriveFolder,
	ThirdPartyShortcut,
	MSExcel_XLS,
	MSExcel_XLSX,
	MSPowerPoint,
	MSWord_DOC,
	MSWord_DOCX,
	OpenOfficeDoc,
	OpenOfficePresentation,
	OpenOfficeSheet,
	PlainText,
	RichText,
	HTML,
	ZippedHTML,
	XML,
	JS,
	PHP,
	PDF,
	EPUB,
	CSV,
	TSV,
	JPEG,
	PNG,
	SVG,
	GIF,
	BMP,
	ZIP,
	RAR,
	TAR,
	ARJ,
	CAB,
	MP3,
	BinaryDefault
}
