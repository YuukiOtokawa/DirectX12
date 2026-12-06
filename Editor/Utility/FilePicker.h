#pragma once

#include <string>
#include <ShObjIdl.h> // IFileOpenDialog / IFileSaveDialog

std::string OpenFileDialog(
	const COMDLG_FILTERSPEC* pFilterSpecs = nullptr,
	UINT filterCount = 0,
	const wchar_t* initialDir = nullptr,
	HWND ownerWindow = nullptr);

std::string SaveFileDialog(
	const COMDLG_FILTERSPEC* pFilterSpecs = nullptr,
	UINT filterCount = 0,
	const wchar_t* defaultExtension = nullptr,
	const wchar_t* defaultFileName = nullptr,
	const wchar_t* initialDir = nullptr,
	HWND ownerWindow = nullptr);

std::string OpenFolderDialog(
	const wchar_t* initialDir = nullptr,
	HWND ownerWindow = nullptr);
