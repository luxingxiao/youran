# Youran Agent 工作规则

每次开始或恢复工作时，先在仓库根目录运行 `./scripts/beads-start`。脚本从本仓库的 GitHub 远端拉取 Beads 数据，刷新任务快照并运行 beads_viewer 分析。同步失败时先恢复连接并重试。新克隆先运行 `bd bootstrap`。

用 `bd ready` 查看可领取任务，`bd update <id> --claim` 领取任务，`bd close <id>` 记录完成结果。用 `bd remember` 保存项目决策和交接信息。可运行 `bv` 交互查看任务。

结束工作前运行 `bd dolt push` 共享任务和记忆，再运行 `bd export -o .beads/issues.jsonl`，将更新后的查看器快照随源码提交。
