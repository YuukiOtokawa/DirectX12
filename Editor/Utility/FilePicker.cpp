#include "FilePicker.h"

#include <filesystem>

namespace {
	void SetDialogInitialDir(IFileDialog* pDialog, const wchar_t* initialDir) {
		if (!pDialog || !initialDir || initialDir[0] == L'\0') {
			return;
		}
		std::error_code ec;
		std::filesystem::path dirPath(initialDir);
		if (!dirPath.is_absolute()) {
			dirPath = std::filesystem::absolute(dirPath, ec);
		}
		if (ec || !std::filesystem::is_directory(dirPath, ec)) {
			return;
		}
		IShellItem* pFolder = nullptr;
		if (SUCCEEDED(SHCreateItemFromParsingName(dirPath.c_str(), nullptr, IID_PPV_ARGS(&pFolder))) && pFolder) {
			pDialog->SetFolder(pFolder);
			pFolder->Release();
		}
	}

	std::string ExtractUtf8Path(IShellItem* pItem) {
		if (!pItem) return "";
		PWSTR pszFilePath = nullptr;
		if (FAILED(pItem->GetDisplayName(SIGDN_FILESYSPATH, &pszFilePath)) || !pszFilePath) {
			return "";
		}
		int len = WideCharToMultiByte(CP_UTF8, 0, pszFilePath, -1, nullptr, 0, nullptr, nullptr);
		std::string filePath;
		if (len > 1) {
			filePath.resize(static_cast<size_t>(len - 1));
			WideCharToMultiByte(CP_UTF8, 0, pszFilePath, -1, &filePath[0], len, nullptr, nullptr);
		}
		CoTaskMemFree(pszFilePath);
		return filePath;
	}
}

std::string OpenFileDialog(const COMDLG_FILTERSPEC* pFilterSpecs, UINT filterCount, const wchar_t* initialDir, HWND ownerWindow) {
	IFileOpenDialog* pDialog = nullptr;
	auto rs = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pDialog));
	if (FAILED(rs) || !pDialog) {
		return "";
	}

	if (pFilterSpecs != nullptr && filterCount > 0) {
		pDialog->SetFileTypes(filterCount, pFilterSpecs);
	}
	else {
		COMDLG_FILTERSPEC defaultFilter = { L"All Files", L"*.*" };
		pDialog->SetFileTypes(1, &defaultFilter);
	}

	SetDialogInitialDir(pDialog, initialDir);

	rs = pDialog->Show(ownerWindow);
	if (FAILED(rs)) {
		pDialog->Release();
		return "";
	}

	IShellItem* pItem = nullptr;
	rs = pDialog->GetResult(&pItem);
	pDialog->Release();
	if (FAILED(rs) || !pItem) {
		return "";
	}

	std::string filePath = ExtractUtf8Path(pItem);
	pItem->Release();
	return filePath;
}

std::string SaveFileDialog(
	const COMDLG_FILTERSPEC* pFilterSpecs,
	UINT filterCount,
	const wchar_t* defaultExtension,
	const wchar_t* defaultFileName,
	const wchar_t* initialDir,
	HWND ownerWindow)
{
	IFileSaveDialog* pDialog = nullptr;
	auto rs = CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pDialog));
	if (FAILED(rs) || !pDialog) {
		return "";
	}

	if (pFilterSpecs != nullptr && filterCount > 0) {
		pDialog->SetFileTypes(filterCount, pFilterSpecs);
	}
	else {
		COMDLG_FILTERSPEC defaultFilter = { L"All Files", L"*.*" };
		pDialog->SetFileTypes(1, &defaultFilter);
	}

	if (defaultExtension && defaultExtension[0] != L'\0') {
		pDialog->SetDefaultExtension(defaultExtension);
	}
	if (defaultFileName && defaultFileName[0] != L'\0') {
		pDialog->SetFileName(defaultFileName);
	}
	SetDialogInitialDir(pDialog, initialDir);

	rs = pDialog->Show(ownerWindow);
	if (FAILED(rs)) {
		pDialog->Release();
		return "";
	}

	IShellItem* pItem = nullptr;
	rs = pDialog->GetResult(&pItem);
	pDialog->Release();
	if (FAILED(rs) || !pItem) {
		return "";
	}

	std::string filePath = ExtractUtf8Path(pItem);
	pItem->Release();
	return filePath;
}

std::string OpenFolderDialog(const wchar_t* initialDir, HWND ownerWindow) {
	IFileOpenDialog* pDialog = nullptr;
	auto rs = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pDialog));
	if (FAILED(rs) || !pDialog) {
		return "";
	}

	DWORD options = 0;
	if (SUCCEEDED(pDialog->GetOptions(&options))) {
		pDialog->SetOptions(options | FOS_PICKFOLDERS | FOS_PATHMUSTEXIST);
	}

	SetDialogInitialDir(pDialog, initialDir);

	rs = pDialog->Show(ownerWindow);
	if (FAILED(rs)) {
		pDialog->Release();
		return "";
	}

	IShellItem* pItem = nullptr;
	rs = pDialog->GetResult(&pItem);
	pDialog->Release();
	if (FAILED(rs) || !pItem) {
		return "";
	}

	std::string folderPath = ExtractUtf8Path(pItem);
	pItem->Release();
	return folderPath;
}
