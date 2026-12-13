#include "result_list.h"
#include <algorithm>

std::wstring_view fileName(std::wstring_view path) {
    const auto slash = path.find_last_of(L"\\/");
    return slash == std::wstring_view::npos ? path : path.substr(slash + 1);
}

void ResultList::reset(ScanResult result) {
    scan_ = std::move(result);
    items_.clear();
    groups_.clear();
    orderIds_.clear();
    query_.clear();
    order_ = GroupOrder::Path;
    reversed_ = false;
    for (int g = 0; g < static_cast<int>(scan_.groups.size()); ++g) {
        const int first = static_cast<int>(items_.size());
        const int count = static_cast<int>(scan_.groups[g].files.size());
        groups_.push_back({first, first, count - 1, g + 1});
        orderIds_.push_back(g);
        for (int f = 0; f < count; ++f)
            items_.push_back({g, f, f != 0});
    }
    rebuild();
}

int ResultList::idAt(int row) const {
    return row >= 0 && row < rows() ? visible_[row] : -1;
}

int ResultList::rowOf(int id) const {
    return id >= 0 && id < static_cast<int>(rows_.size()) ? rows_[id] : -1;
}

bool ResultList::eligible(int id) const {
    return !kept(id) && !removed(id) && item(id).status != FileStatus::Staged;
}

const wchar_t* ResultList::label(int id) const {
    switch (item(id).status) {
    case FileStatus::Recycled: return L"已回收";
    case FileStatus::Failed: return L"清理失败";
    case FileStatus::Staged: return L"已暂存";
    default: return kept(id) ? L"保留" : item(id).checked ? L"待清理" : L"跳过";
    }
}

void ResultList::search(std::wstring query) {
    query_ = std::move(query);
    rebuild();
}

void ResultList::sortBy(GroupOrder order, bool reverse) {
    order_ = order;
    reversed_ = reverse;
    std::sort(orderIds_.begin(), orderIds_.end(), [&](int a, int b) {
        if (reverse) std::swap(a, b);
        const auto& left = scan_.groups[a];
        const auto& right = scan_.groups[b];
        if (order == GroupOrder::Name) {
            const auto x = fileName(left.files.front()), y = fileName(right.files.front());
            const int cmp = CompareStringOrdinal(x.data(), static_cast<int>(x.size()),
                                                y.data(), static_cast<int>(y.size()), TRUE);
            if (cmp != CSTR_EQUAL) return cmp == CSTR_LESS_THAN;
        } else if (order == GroupOrder::Space) {
            const auto x = left.fileSize * groups_[a].copies;
            const auto y = right.fileSize * groups_[b].copies;
            if (x != y) return x > y;
        } else if (order == GroupOrder::Size && left.fileSize != right.fileSize) {
            return left.fileSize > right.fileSize;
        } else if (order == GroupOrder::Copies && groups_[a].copies != groups_[b].copies) {
            return groups_[a].copies > groups_[b].copies;
        }
        return a < b;
    });
    rebuild();
}

void ResultList::rebuild() {
    visible_.clear();
    rows_.assign(items_.size(), -1);
    visibleGroups_ = 0;
    selection_ = {};
    int number = 0;
    for (const int g : orderIds_) {
        groups_[g].number = ++number;
        const auto& group = scan_.groups[g];
        if (!query_.empty() && std::none_of(group.files.begin(), group.files.end(), [&](const auto& path) {
            const auto name = fileName(path);
            return FindStringOrdinal(FIND_FROMSTART, name.data(), static_cast<int>(name.size()),
                query_.data(), static_cast<int>(query_.size()), TRUE) >= 0;
        })) continue;
        ++visibleGroups_;
        const int first = groups_[g].first;
        for (int i = first; i < first + static_cast<int>(group.files.size()); ++i) {
            rows_[i] = rows();
            visible_.push_back(i);
            if (!eligible(i)) continue;
            ++selection_.available;
            if (items_[i].checked) {
                ++selection_.count;
                selection_.bytes += group.fileSize;
            }
        }
    }
}

void ResultList::setChecked(int id, bool checked) {
    if (items_[id].checked == checked) return;
    items_[id].checked = checked;
    if (checked) {
        ++selection_.count;
        selection_.bytes += group(id).fileSize;
    } else {
        --selection_.count;
        selection_.bytes -= group(id).fileSize;
    }
}

bool ResultList::toggle(int id) {
    if (rowOf(id) < 0 || !eligible(id)) return false;
    setChecked(id, !items_[id].checked);
    return true;
}

void ResultList::checkVisible(bool checked) {
    for (const int id : visible_)
        if (eligible(id)) setChecked(id, checked);
}

bool ResultList::keep(int id) {
    if (rowOf(id) < 0 || !eligible(id)) return false;
    // 交换两份文件的处理方式，其他副本的勾选和整组待清理容量均不变。
    auto& current = groups_[items_[id].group].keeper;
    items_[current].checked = items_[id].checked;
    items_[id].checked = false;
    items_[id].status = FileStatus::Ready;
    current = id;
    return true;
}

std::vector<CleanupTask> ResultList::tasks() const {
    std::vector<CleanupTask> tasks;
    tasks.reserve(selection_.count);
    for (const int id : visible_) {
        if (!item(id).checked || !eligible(id)) continue;
        tasks.push_back({static_cast<size_t>(id), path(id), path(keeper(id)),
                         group(id).md5, group(id).fileSize});
    }
    return tasks;
}

void ResultList::record(int id, bool recycled, const std::wstring& recoveryPath) {
    auto& file = items_[id];
    if (recycled || !recoveryPath.empty()) {
        if (rowOf(id) >= 0) {
            setChecked(id, false);
            --selection_.available;
        }
        file.checked = false;
    }
    if (recycled) {
        file.status = FileStatus::Recycled;
        --groups_[file.group].copies;
        --scan_.totalDup;
        scan_.wastedBytes -= group(id).fileSize;
    } else if (!recoveryPath.empty()) {
        // 暂存项只供定位和手动恢复，重试和全选都不能再次处理它。
        file.status = FileStatus::Staged;
        scan_.groups[file.group].files[file.file] = recoveryPath;
    } else {
        file.status = FileStatus::Failed;
    }
}
