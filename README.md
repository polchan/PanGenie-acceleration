# PanGenie 加速版 / acceleration

基于 [Jana Ebler 等人开发的 PanGenie](https://github.com/eblerjana/PanGenie) 的非官方分支。该项目保留上游图索引和 HMM 分型算法，为双端压缩输入增加 Rust 解压与有界队列预取，并支持直接写出 BGZF VCF 和可选 CSI 索引。

**[查看 7 个样品的 chr01 基因型准确率和性能报告](BENCHMARKS.md)** · [版权、引用和依赖](NOTICE.md) · [MIT 许可](LICENSE.md)

| 测试范围 | 结果 |
|---|---|
| 基础分支 `v4.2.2-fork.2`，7 个样品 chr01 | 对照真值，1,505,421 / 1,530,730 个 GT 一致（98.3466%） |
| 模式 7 实验构建，单个样品 chr01 | 同批单流平均 606.24 秒，模式 7 平均 426.77 秒，耗时降低 29.60% |
| 模式 7 实验构建的 6 次重复 | 与该样品基础分支的压缩 VCF 逐字节一致 |

当前源码候选版 `v4.2.2-acceleration.1-rc.1` 已加入重复读取 EOF 的修复。上表来自此前的基础版和实验构建。候选版的多样品回归及全基因组性能仍待验证。

## Linux 构建

准备 CMake 3.16+、C++20 编译器、pkg-config、Jellyfish 2.2.10 的开发文件（`jellyfish-2.0`）、cereal、zlib 以及近期稳定版 Rust 和 Cargo。`-I` 需要 `bcftools`。Rust 依赖版本由 [Cargo.lock](rust/Cargo.lock) 固定。首次构建需要能获取这些依赖，或已缓存相应版本。

```bash
git clone https://github.com/polchan/PanGenie-acceleration.git
cd PanGenie-acceleration
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4 --target PanGenie PanGenie-index tests
build/src/PanGenie --version
(cd build && ctest --output-on-failure && TRIAL_IO=7 ctest --output-on-failure)
```

构建默认包含 Rust 模块。运行时显式设置 `TRIAL_IO=7` 启用双流和预取，省略或设置 `TRIAL_IO=0` 使用 C++ 单流。若只需要 C++ 版，可在独立构建目录配置 `-DPANGENIE_ACCELERATION=OFF`。此时版本输出带有 `C++ only`，环境变量不会启用加速。

Rust 解压路径适用于本地可定位的 gzip/BGZF 文件，要求 BGZF 末尾有结束块。使用旧版 Conda 编译环境时，请确认目标系统库满足 Rust 的运行时要求。若链接报 `getauxval` 未定义，优先更新编译器的 sysroot，或在匹配的 Linux 环境构建。也可用 `cargo build --manifest-path rust/Cargo.toml --release --locked` 单独构建，在 CMake 配置时用 `-DPGIO_LIBRARY=/absolute/path/to/libpgio.a` 指定同一目标平台的库。

## 预建索引和逐样品分型

将下方示例路径替换为自己的输入。相同参考序列、单倍型面板及索引参数可以复用索引。每个样品使用不同的输出前缀。

```bash
build/src/PanGenie-index -r reference.fa -v panel.vcf -o panel
TRIAL_IO=7 build/src/PanGenie -f panel \
  -i "sample_R1.fq.gz sample_R2.fq.gz" -s sample -o sample \
  -j 32 -t 1 -u -I
```

`-i` 接收一个带引号的路径列表。默认输出 `sample_genotyping.vcf.gz`，`-I` 同时创建 `.csi`。省略 `-I` 可跳过 CSI。使用 `-V` 可写出纯文本 VCF，请不要同时指定 `-I`。请先用自己的代表性样品与单流输出比对，再决定批量运行参数。

## 引用

研究中使用 PanGenie 时请引用 Ebler et al., *Pangenome-based genome inference allows efficient and accurate genotyping across a wide spectrum of variant classes*, Nature Genetics 54, 518–525 (2022). [DOI 10.1038/s41588-022-01043-w](https://doi.org/10.1038/s41588-022-01043-w)。建议另行记录本分支的提交号、编译设置和 `TRIAL_IO` 取值。
