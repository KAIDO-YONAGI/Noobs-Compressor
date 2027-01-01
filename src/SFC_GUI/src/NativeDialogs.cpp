#include "NativeDialogs.h"

#include <shobjidl.h>
#include <shlobj.h>

/*
 * 原生对话框实现。
 *
 * main() 已在启动时调用 OleInitialize；这里每次调用仍用 ComScope 获取/释放
 * 当前线程的 COM 引用，保证即使将来从其它线程调用也能正常工作。IFileOpenDialog
 * 通过 SIGDN_FILESYSPATH 返回文件系统路径，用户取消时返回空结果。
 */
namespace
{
// 线程 COM 初始化守卫：仅在本对象成功初始化时于析构中反初始化。
class ComScope
{
public:
    ComScope()
        : m_hr(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))
    {
    }

    ~ComScope()
    {
        if (SUCCEEDED(m_hr)) {
            CoUninitialize();
        }
    }

    bool usable() const
    {
        return SUCCEEDED(m_hr) || m_hr == RPC_E_CHANGED_MODE;
    }

private:
    HRESULT m_hr;
};

std::wstring itemPath(IShellItem *item)
{
    // 请求文件系统路径（而非显示名称），失败时返回空字符串。
    PWSTR path = nullptr;
    const HRESULT hr = item->GetDisplayName(SIGDN_FILESYSPATH, &path);
    std::wstring result;
    if (SUCCEEDED(hr) && path) {
        result = path;
        CoTaskMemFree(path);
    }
    return result;
}

IFileOpenDialog *createDialog(const std::wstring &title, DWORD options,
                              const std::vector<NativeDialogs::FileFilter> &filters)
{
    // 创建系统文件对话框并合并调用方选项；过滤器数组在本次调用期间保持有效。
    IFileOpenDialog *dialog = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_IFileOpenDialog, reinterpret_cast<void **>(&dialog));
    if (FAILED(hr) || !dialog) {
        return nullptr;
    }

    DWORD currentOptions = 0;
    dialog->GetOptions(&currentOptions);
    dialog->SetOptions(currentOptions | FOS_FORCEFILESYSTEM | options);
    if (!title.empty()) {
        dialog->SetTitle(title.c_str());
    }

    if (!filters.empty()) {
        std::vector<COMDLG_FILTERSPEC> specs(filters.size());
        for (size_t i = 0; i < filters.size(); ++i) {
            specs[i].pszName = filters[i].label.c_str();
            specs[i].pszSpec = filters[i].pattern.c_str();
        }
        dialog->SetFileTypes(static_cast<UINT>(specs.size()), specs.data());
        dialog->SetFileTypeIndex(1);
    }

    return dialog;
}

void showMessage(HWND parent, const std::wstring &title, const std::wstring &text, UINT icon)
{
    // 模态消息框：调用期间阻塞，父窗口使用调用方传入的所有者句柄。
    MessageBoxW(parent, text.c_str(), title.c_str(), MB_OK | icon | MB_SETFOREGROUND);
}
}

namespace NativeDialogs
{
std::vector<std::wstring> openFiles(HWND parent, const std::wstring &title,
                                    const std::vector<FileFilter> &filters, bool multiple)
{
    // 多选时通过 GetResults() 收集全部 IShellItem；单选时通过 GetResult()。
    std::vector<std::wstring> paths;
    ComScope com;
    if (!com.usable()) {
        return paths;
    }

    IFileOpenDialog *dialog = createDialog(
        title,
        static_cast<DWORD>(FOS_FILEMUSTEXIST) |
            (multiple ? static_cast<DWORD>(FOS_ALLOWMULTISELECT) : 0),
        filters);
    if (!dialog) {
        return paths;
    }

    const HRESULT showResult = dialog->Show(parent);
    if (FAILED(showResult)) {
        dialog->Release();
        return paths;
    }

    if (multiple) {
        IShellItemArray *results = nullptr;
        if (SUCCEEDED(dialog->GetResults(&results)) && results) {
            DWORD count = 0;
            results->GetCount(&count);
            paths.reserve(count);
            for (DWORD i = 0; i < count; ++i) {
                IShellItem *item = nullptr;
                if (SUCCEEDED(results->GetItemAt(i, &item)) && item) {
                    std::wstring path = itemPath(item);
                    if (!path.empty()) {
                        paths.push_back(std::move(path));
                    }
                    item->Release();
                }
            }
            results->Release();
        }
    } else {
        IShellItem *item = nullptr;
        if (SUCCEEDED(dialog->GetResult(&item)) && item) {
            std::wstring path = itemPath(item);
            if (!path.empty()) {
                paths.push_back(std::move(path));
            }
            item->Release();
        }
    }

    dialog->Release();
    return paths;
}

std::wstring pickFolder(HWND parent, const std::wstring &title, const std::wstring &initialDirectory)
{
    // 文件夹模式使用 FOS_PICKFOLDERS；初始目录经 SHCreateItemFromParsingName 设置。
    ComScope com;
    if (!com.usable()) {
        return {};
    }

    IFileOpenDialog *dialog = createDialog(title, FOS_PICKFOLDERS | FOS_PATHMUSTEXIST, {});
    if (!dialog) {
        return {};
    }

    if (!initialDirectory.empty()) {
        IShellItem *folder = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(initialDirectory.c_str(), nullptr, IID_IShellItem,
                                                 reinterpret_cast<void **>(&folder))) && folder) {
            dialog->SetFolder(folder);
            folder->Release();
        }
    }

    std::wstring path;
    if (SUCCEEDED(dialog->Show(parent))) {
        IShellItem *item = nullptr;
        if (SUCCEEDED(dialog->GetResult(&item)) && item) {
            path = itemPath(item);
            item->Release();
        }
    }

    dialog->Release();
    return path;
}

void warning(HWND parent, const std::wstring &title, const std::wstring &text)
{
    showMessage(parent, title, text, MB_ICONWARNING);
}

void information(HWND parent, const std::wstring &title, const std::wstring &text)
{
    showMessage(parent, title, text, MB_ICONINFORMATION);
}

void error(HWND parent, const std::wstring &title, const std::wstring &text)
{
    showMessage(parent, title, text, MB_ICONERROR);
}
}
