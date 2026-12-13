#pragma once

#include "cleanup.h"
#include "scanner.h"

enum class GroupOrder { Path, Name, Space, Size, Copies };
enum class FileStatus { Ready, Recycled, Failed, Staged };

struct FileItem {
    int group;
    int file;
    bool checked;
    FileStatus status = FileStatus::Ready;
};

struct Selection {
    int available = 0;
    int count = 0;
    uint64_t bytes = 0;
};

// 文件编号在一次扫描内保持不变。搜索、排序和界面选择只影响行号映射。
class ResultList {
public:
    void reset(ScanResult result = {});
    void search(std::wstring query);
    void sortBy(GroupOrder order, bool reverse = false);
    const ScanResult& scan() const { return scan_; }
    const std::wstring& query() const { return query_; }
    GroupOrder order() const { return order_; }
    bool reversed() const { return reversed_; }
    int rows() const { return static_cast<int>(visible_.size()); }
    int visibleGroups() const { return visibleGroups_; }
    const Selection& selection() const { return selection_; }

    int idAt(int row) const;
    int rowOf(int id) const;
    const FileItem& item(int id) const { return items_[id]; }
    const DuplicateGroup& group(int id) const { return scan_.groups[item(id).group]; }
    int groupNumber(int id) const { return groups_[item(id).group].number; }
    const std::wstring& path(int id) const { return group(id).files[item(id).file]; }
    bool kept(int id) const { return keeper(id) == id; }
    bool removed(int id) const { return item(id).status == FileStatus::Recycled; }
    bool eligible(int id) const;
    const wchar_t* label(int id) const;

    bool toggle(int id);
    bool keep(int id);
    void checkVisible(bool checked);
    std::vector<CleanupTask> tasks() const;
    void record(int id, bool recycled, const std::wstring& recoveryPath);

private:
    struct Group {
        int first;
        int keeper;
        int copies;
        int number;
    };
    int keeper(int id) const { return groups_[item(id).group].keeper; }
    void rebuild();
    void setChecked(int id, bool checked);

    ScanResult scan_;
    std::vector<FileItem> items_;
    std::vector<Group> groups_;
    std::vector<int> orderIds_;
    std::vector<int> visible_;
    std::vector<int> rows_;
    int visibleGroups_ = 0;
    std::wstring query_;
    GroupOrder order_ = GroupOrder::Path;
    bool reversed_ = false;
    Selection selection_;
};

std::wstring_view fileName(std::wstring_view path);
