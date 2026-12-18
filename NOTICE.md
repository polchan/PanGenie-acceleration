# 版权、贡献和引用

PanGenie 加速版 / acceleration 是独立维护的非官方分支。项目名称用于说明上游来源和兼容性，不代表上游作者或机构的背书。

## 上游 PanGenie

Copyright (c) 2020 Jana Ebler

本项目基于 [eblerjana/PanGenie v4.2.2 源码](https://github.com/eblerjana/PanGenie/tree/32c65e8ae47bbef3efec2d8ed01ea787cdf5d9ef)，保留[完整 MIT 许可和免责声明](LICENSE.md)。复制、修改或分发软件或其实质部分时，请一并保留原版权和授权声明。原算法和相关研究成果归原作者及相应权利人所有。

请引用 Ebler et al., [Pangenome-based genome inference allows efficient and accurate genotyping across a wide spectrum of variant classes](https://doi.org/10.1038/s41588-022-01043-w), Nature Genetics 54, 518–525 (2022)。

## 本分支

基础分支 `5106eb6` 的贡献者包括 Xiaoshen 和 polchan。修改包括 gzip/BGZF 输入、压缩输出、CSI 支持及失败回滚。本次源代码发布另外集成了 Rust 双流预取、EOF 状态修复、构建时计数器适配和旧系统子进程错误处理。本分支新增代码沿用 MIT 许可。原项目及第三方组件保留各自的版权和许可。

## 第三方组件

- 随附的 Catch v2.13.9 单头文件保留 Two Blue Cubes Ltd. 及其他贡献者声明，适用 [Boost Software License 1.0](tests/LICENSE_1_0.txt)。`tests/data` 为上游单元测试夹具。
- [Jellyfish](https://github.com/gmarcais/Jellyfish) 从构建环境获取。加速构建只在构建目录的头文件副本中将两个统计计数器改为原子类型，保留原声明。请按实际安装版本核对其许可，尤其是重新分发链接产物时。
- C++ 依赖 [cereal](https://github.com/USCiLab/cereal) 和 [zlib](https://zlib.net/)。Rust 读取库依赖 [flate2](https://crates.io/crates/flate2/1.1.10) 和 [zlib-rs](https://crates.io/crates/zlib-rs/0.6.8)。可选 CSI 步骤调用外部 [bcftools](https://github.com/samtools/bcftools)。这些外部依赖未打包，受各自许可约束。

本次只发布源码、上游测试夹具及汇总评测。报告未授权获取或再分发评测使用的测序数据、真值和个体分型文件。
