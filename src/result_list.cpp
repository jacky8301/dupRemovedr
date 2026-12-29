#include "result_list.h"
#include <algorithm>
#include <numeric>

std::wstring_view fileName(std::wstring_view path) {
    size_t pos = path.size();
    while (pos && path[pos - 1] != L'\\' && path[pos - 1] != L'/') --pos;
    return path.substr(pos);
}

void ResultList::reset(ScanResult result) {
    // 重新扫描时释放上一轮的大数组，避免后续只扫描少量文件仍长期占用内存。
    *this = ResultList{};
    scan_ = std::move(result);
    size_t total = 0;
    for (const auto& group : scan_.groups) total += group.files.size();
    items_.reserve(total);
    visible_.reserve(total);
    groups_.reserve(scan_.groups.size());
    orderIds_.reserve(scan_.groups.size());
    for (int g = 0; g < static_cast<int>(scan_.groups.size()); ++g) {
        const int first = static_cast<int>(items_.size());
        const auto& files = scan_.groups[g].files;
        const int count = static_cast<int>(files.size());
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

bool ResultList::matches(int g) const {
    if (query_.empty()) return true;
    for (const auto& path : scan_.groups[g].files) {
        const auto value = fileName(path);
        if (value.size() >= query_.size() &&
            FindStringOrdinal(FIND_FROMSTART, value.data(), static_cast<int>(value.size()),
                              query_.data(), static_cast<int>(query_.size()), TRUE) >= 0)
            return true;
    }
    return false;
}

void ResultList::search(std::wstring query) {
    if (query == query_) return;
    // 在原搜索词尾部继续输入时，新结果必为当前结果的子集。
    const bool narrow = !query_.empty() && query.compare(0, query_.size(), query_) == 0;
    query_ = std::move(query);
    for (int g = 0; g < static_cast<int>(groups_.size()); ++g) {
        if (!narrow || groups_[g].visible) groups_[g].visible = matches(g);
    }
    rebuild();
}

void ResultList::sortBy(GroupOrder order, bool reverse) {
    // 只在实际按名称排序时计算一次组首文件名，避免比较器反复查找分隔符。
    std::vector<std::wstring_view> names;
    if (order == GroupOrder::Name && (order != order_ || orderDirty_)) {
        names.reserve(scan_.groups.size());
        for (const auto& group : scan_.groups) names.push_back(fileName(group.files.front()));
    }
    const auto less = [&](int a, int b) {
        if (reverse) std::swap(a, b);
        const auto& left = scan_.groups[a];
        const auto& right = scan_.groups[b];
        if (order == GroupOrder::Name) {
            const auto x = names[a], y = names[b];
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
    };
    if (order == order_ && !orderDirty_) {
        if (reverse == reversed_) return;
        std::reverse(orderIds_.begin(), orderIds_.end());
    } else if (order == GroupOrder::Path) {
        // 扫描结果已经按路径排序，组编号就是默认顺序。
        std::iota(orderIds_.begin(), orderIds_.end(), 0);
        if (reverse) std::reverse(orderIds_.begin(), orderIds_.end());
    } else {
        std::sort(orderIds_.begin(), orderIds_.end(), less);
    }
    order_ = order;
    reversed_ = reverse;
    orderDirty_ = false;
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
        if (!groups_[g].visible) continue;
        const auto& group = scan_.groups[g];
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

std::vector<CleanupTarget> ResultList::cleanupTargets() const & {
    std::vector<CleanupTarget> targets;
    targets.reserve(selection_.count);
    for (const int id : visible_) {
        if (!item(id).checked || !eligible(id)) continue;
        targets.push_back({id, item(id).file, item(keeper(id)).file, group(id)});
    }
    return targets;
}

std::vector<CleanupTask> ResultList::tasks() const {
    std::vector<CleanupTask> tasks;
    tasks.reserve(selection_.count);
    for (const auto& target : cleanupTargets()) tasks.push_back(target.snapshot());
    return tasks;
}

void ResultList::record(int id, bool recycled, const std::wstring& recoveryPath) {
    if (id < 0 || id >= static_cast<int>(items_.size()) || !eligible(id)) return;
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
        if (order_ == GroupOrder::Space || order_ == GroupOrder::Copies) orderDirty_ = true;
        --scan_.totalDup;
        scan_.wastedBytes -= group(id).fileSize;
    } else if (!recoveryPath.empty()) {
        // 暂存项只供定位和手动恢复，重试和全选都不能再次处理它。
        const bool renamed = fileName(path(id)) != fileName(recoveryPath);
        scan_.groups[file.group].files[file.file] = recoveryPath;
        file.status = FileStatus::Staged;
        if (renamed) {
            if (file.file == 0 && order_ == GroupOrder::Name) orderDirty_ = true;
            auto& visible = groups_[file.group].visible;
            const bool match = matches(file.group);
            if (visible != match) {
                visible = match;
                rebuild();
            }
        }
    } else {
        file.status = FileStatus::Failed;
    }
}
