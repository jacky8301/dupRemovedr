#include "../src/result_list.h"
#include "test_support.h"
#include <algorithm>
#include <chrono>
#include <random>

static ScanResult sample() {
    ScanResult result;
    result.groups = {
        {"a", {L"D:\\A\\z.jpg", L"D:\\B\\图片.JPG", L"D:\\C\\图片 2.jpg"}, 40},
        {"b", {L"D:\\B\\a.txt", L"D:\\C\\说明.txt"}, 60},
        {"c", {L"D:\\C\\b.jpg", L"D:\\D\\b-copy.jpg", L"D:\\E\\x.jpg", L"D:\\F\\y.jpg"}, 20}
    };
    result.totalFiles = 12;
    result.totalDup = 6;
    result.wastedBytes = 200;
    return result;
}

static bool valid(const ResultList& list) {
    const auto tasks = list.tasks();
    size_t index = 0;
    int available = 0;
    uint64_t bytes = 0;
    for (int row = 0; row < list.rows(); ++row) {
        const int id = list.idAt(row);
        if (list.rowOf(id) != row) return false;
        if (list.eligible(id)) ++available;
        if (!list.item(id).checked) continue;
        if (!list.eligible(id) || index >= tasks.size()) return false;
        const auto& task = tasks[index++];
        if (task.path != list.path(id) || task.row != static_cast<size_t>(id) ||
            task.expectedHash != list.group(id).md5 || task.expectedSize != list.group(id).fileSize)
            return false;
        const auto& group = list.group(id);
        int kept = 0;
        for (int i = 0; i < static_cast<int>(group.files.size()); ++i) {
            const int other = id - list.item(id).file + i;
            if (!list.kept(other)) continue;
            if (list.path(other) != task.keptPath || list.removed(other)) return false;
            ++kept;
        }
        if (kept != 1) return false;
        bytes += task.expectedSize;
    }
    return tasks.size() == index && list.selection().count == static_cast<int>(index) &&
           list.selection().bytes == bytes && list.selection().available == available;
}

static bool testLargeView() {
    ScanResult scan;
    constexpr int count = 50000;
    scan.groups.reserve(count);
    for (int g = 0; g < count; ++g) {
        const auto name = std::to_wstring(g) + L".txt";
        const auto bytes = static_cast<uint64_t>(g + 1);
        scan.groups.push_back({"sample", {L"D:\\文档\\" + name,
            (g % 1000 == 0 ? L"D:\\备份\\目标-" : L"D:\\备份\\副本-") + name}, bytes});
        scan.wastedBytes += bytes;
    }
    scan.totalFiles = count * 2;
    scan.totalDup = count;
    ResultList list;
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    list.reset(std::move(scan));
    list.sortBy(GroupOrder::Space);
    const auto sorted = Clock::now();
    list.search(L"目标");
    const auto filtered = Clock::now();
    bool ok = list.rows() == 100 && list.visibleGroups() == 50 && list.idAt(0) == 98000 && valid(list);
    list.checkVisible(false);
    list.search(L"");
    const auto restored = Clock::now();
    ok &= list.rows() == count * 2 && list.selection().count == count - 50 && list.idAt(0) == count * 2 - 2;
    const auto elapsed = [](auto a, auto b) {
        return std::chrono::duration<double, std::milli>(b - a).count();
    };
    std::printf("10 万行，建立视图和排序 %.1f ms，搜索 %.1f ms，取消可见勾选和恢复视图 %.1f ms\n",
                elapsed(start, sorted), elapsed(sorted, filtered), elapsed(filtered, restored));
    return expect(ok, "大量分组切换筛选后，勾选状态及可见行仍正确");
}

static bool testFilteredOrdering() {
    ResultList list;
    list.reset(sample());
    list.search(L"图");
    list.search(L"图片 2");
    list.sortBy(GroupOrder::Name);
    list.sortBy(GroupOrder::Name, true);
    bool ok = expect(list.rows() == 3 && list.idAt(0) == 0 && list.groupNumber(0) == 1 && valid(list),
                     "连续输入和反向排序保留整组，组号与未筛选时一致");
    list.search(L"图片 2.X");
    list.search(L"图片 2.XX");
    ok &= expect(list.rows() == 0 && list.cleanupTargets().empty(), "在零匹配结果上继续输入不会恢复隐藏组");
    list.search(L".JpG");
    ok &= expect(list.rows() == 7 && list.idAt(0) == 0 && list.idAt(3) == 5 && valid(list),
                 "替换查询词会重新检查隐藏组，英文扩展名大小写不敏感");
    list.search(L"");
    list.sortBy(GroupOrder::Space);
    list.record(1, true, L"");
    list.record(1, true, L"");
    list.record(0, true, L"");
    list.sortBy(GroupOrder::Space);
    ok &= expect(list.idAt(0) == 3 && list.scan().totalDup == 5 && list.scan().wastedBytes == 160 &&
                 valid(list), "回收后相同排序条件按新容量重排，重复结果和保留项不会重复扣减");
    list.sortBy(GroupOrder::Path, true);
    ok &= expect(list.idAt(0) == 5 && list.idAt(4) == 3 && list.idAt(6) == 0 && valid(list),
                 "恢复路径逆序时不翻转组内文件");
    list.reset(sample());
    const auto tasks = list.tasks();
    {
        const auto targets = list.cleanupTargets();
        list.keep(1);
        list.search(L"说明");
        const auto task = targets.front().snapshot();
        ok &= expect(targets.size() == tasks.size() && task.path == tasks[0].path &&
                     task.keptPath == tasks[0].keptPath && task.expectedHash == tasks[0].expectedHash &&
                     task.expectedSize == tasks[0].expectedSize && task.row == tasks[0].row,
                     "任务固定确认时的副本与保留编号，不会随可见行或勾选改变");
    }
    list.reset();
    ok &= expect(!list.rows() && list.query().empty() && list.selection().count == 0 &&
                 list.order() == GroupOrder::Path && !list.reversed() && tasks[0].path == L"D:\\B\\图片.JPG",
                 "重置清除排序、筛选和勾选，独立任务快照仍然有效");
    return ok;
}

int main() {
    ResultList list;
    list.reset(sample());
    bool ok = expect(valid(list) && list.rows() == 9 && list.visibleGroups() == 3 &&
                     list.selection().count == 6 && list.selection().bytes == 200,
                     "每组默认保留第一份，待清理总量和扫描统计一致");
    ok &= expect(!list.toggle(0) && list.toggle(1) && list.keep(1) && list.kept(1) &&
                 !list.item(0).checked && list.item(2).checked && valid(list),
                 "切换到未勾选文件时原保留项不会自动勾选");
    list.search(L"图片");
    ok &= expect(list.rows() == 3 && list.tasks().size() == 1 &&
                 list.tasks()[0].path == L"D:\\C\\图片 2.jpg" &&
                 list.tasks()[0].keptPath == L"D:\\B\\图片.JPG" &&
                 !list.toggle(4) && !list.keep(4) && valid(list),
                 "搜索显示整组，隐藏组无法改动且不会进入清理任务");
    list.checkVisible(false);
    list.search(L"");
    ok &= expect(valid(list) && list.selection().count == 4 && list.selection().bytes == 120,
                 "取消全选只影响当前可见副本");
    list.sortBy(GroupOrder::Copies);
    ok &= expect(list.idAt(0) == 5 && list.rowOf(1) == 5 && valid(list), "按副本数排序保持文件身份");
    list.sortBy(GroupOrder::Name);
    ok &= expect(list.idAt(0) == 3 && valid(list), "按名称排序保持组内顺序");
    list.sortBy(GroupOrder::Size);
    ok &= expect(list.idAt(0) == 3 && valid(list), "按文件大小排序");
    list.sortBy(GroupOrder::Space);
    ok &= expect(list.idAt(0) == 0 && valid(list), "按可释放空间排序使用副本总大小");
    list.record(6, true, L"");
    list.record(7, false, L"D:\\暂存\\x.jpg");
    list.record(8, false, L"");
    list.checkVisible(true);
    ok &= expect(valid(list) && list.selection().count == 4 && !list.keep(6) && !list.keep(7) &&
                 !list.toggle(6) && !list.toggle(7) && list.path(7) == L"D:\\暂存\\x.jpg" &&
                 list.item(8).checked && list.scan().totalDup == 5 && list.scan().wastedBytes == 180,
                 "回收和暂存项不能再勾选，普通失败项可重试");
    list.search(L"无匹配项");
    ok &= expect(list.rows() == 0 && list.tasks().empty() && valid(list), "零匹配时绝不清理隐藏结果");

    // 用固定种子反复交错排序、换保留项、搜索和全选，核对每一步的任务快照。
    std::mt19937 random(20261214);
    bool stable = true;
    const wchar_t* queries[] = {L"", L".JpG", L"说明", L"图片", L"x", L"---"};
    for (int i = 0; i < 4000 && stable; ++i) {
        const int id = static_cast<int>(random() % 9);
        switch (random() % 5) {
        case 0: list.search(queries[random() % std::size(queries)]); break;
        case 1: list.toggle(id); break;
        case 2: list.keep(id); break;
        case 3: list.checkVisible((random() % 2) != 0); break;
        case 4: list.sortBy(static_cast<GroupOrder>(random() % 5), random() % 2 != 0); break;
        }
        stable = valid(list);
    }
    ok &= expect(stable, "交错操作后勾选、保留、容量和实际任务一致");
    ok &= testFilteredOrdering();
    ok &= testLargeView();
    return ok ? 0 : 1;
}
