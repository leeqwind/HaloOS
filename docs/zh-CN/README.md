# HaloOS 文档索引

[项目首页](../../README.zh-CN.md) | [English](../README.md)

## 第一次运行 HaloOS

1. **从源码得到 ISO。** 在 Windows 上安装工具链、构建镜像并读取校验结果。持有已构建镜像时可直接设置虚拟机。[构建与验证](build-and-test.md)
2. **启动来宾。** 为 Workstation 17 选择引导固件、挂载光驱、指定 `e1000`，用 `version` 和 `net` 核对结果。[VMware 启动与电源](vmware.md)
3. **获得第一条回答。** 根据服务端选择 Responses 或 Chat Completions，填写模型 ID，在 GUI 或 CLI 发送消息。[模型配置与对话](chat.md)

## 使用中的问题

| 想做什么 | 阅读 |
| --- | --- |
| 查找 `model.cfg`、恢复密钥、保留对话背景或重试上一条消息 | [模型配置与对话](chat.md) |
| 启用内置能力，或编写自定义技能和模型工具 | [技能与模型工具](extensions.md) |
| 使用第二块磁盘、在重启后读回文件、保存编辑或结束后台作业 | [命令行、持久化存储与文本编辑](storage-and-shell.md) |
| 分清地址获取、DNS、TCP 端口、TLS 校验和 API 鉴权问题 | [网络配置与连接诊断](networking.md) |

## 开发 HaloOS

- [长期记忆设计](long-term-memory.md)说明拟议的交互、持久化和验收条件。

从系统架构了解哪段代码拥有要修改的行为，再按工作类型选择入口。新增磁盘工具可以只构建一个 HPX。修改引导、内核或随镜像分发的工具时，需要重新构建 ISO 并验证受影响的路径。[系统架构](architecture.md)、[开发 HPX 工具](hpx-sdk.md)、[构建与验证](build-and-test.md)
