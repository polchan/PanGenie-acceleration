# PanGenie 加速版 / acceleration

[中文](#中文) · [English](#english) · [预发布版 / Pre-release](https://github.com/polchan/PanGenie-acceleration/releases/tag/v4.2.2-acceleration.1-rc.1)

## 中文

这是 [Jana Ebler 等人开发的 PanGenie](https://github.com/eblerjana/pangenie) 的非官方 fork，基于上游提交 [32c65e8](https://github.com/eblerjana/pangenie/commit/32c65e8ae47bbef3efec2d8ed01ea787cdf5d9ef)。本分支保留上游图索引和 HMM 分型算法，为双端压缩输入增加 Rust 双流解压与有界队列预取，并支持直接写出 BGZF VCF 和可选 CSI 索引。

**启用加速**　构建默认包含 Rust 模块。运行时设置 `TRIAL_IO=7` 才会启用双流预取。省略该变量或设置 `TRIAL_IO=0` 时使用 C++ 单流。

### 测试结果

**[查看 7 个样品的 chr01 基因型准确率和性能报告](BENCHMARKS.md)** · [版权、引用和依赖](NOTICE.md) · [MIT 许可](LICENSE.md)

| 测试范围 | 结果 |
|---|---|
| 基础分支 `v4.2.2-fork.2`，7 个样品 chr01 | 对照真值，1,505,421 / 1,530,730 个 GT 一致（98.3466%） |
| 模式 7 实验构建，单个样品 chr01 | 同批单流平均 606.24 秒，模式 7 平均 426.77 秒，耗时降低 29.60% |
| 模式 7 实验构建的 6 次重复 | 与该样品基础分支的压缩 VCF 逐字节一致 |

准确率按真值位点合并计算，缺失计为未命中。计时包括加载预建索引、读取、计数、分型及写出压缩 VCF 和 CSI，不含首次建索引和事后评分。

当前源码候选版 `v4.2.2-acceleration.1-rc.1` 已修复重复读取文件末尾时的误报。上表来自此前的基础版和实验构建。候选版的多样品回归及全基因组性能仍待验证。

### Linux 构建

准备 CMake 3.16+、C++20 编译器、pkg-config、Jellyfish 2.2.10 的开发文件（`jellyfish-2.0`）、cereal、zlib 以及近期稳定版 Rust 和 Cargo。`-I` 需要 `bcftools`。Rust 依赖版本由 [Cargo.lock](rust/Cargo.lock) 固定。首次构建需要能获取这些依赖，或已缓存相应版本。

```bash
git clone https://github.com/polchan/PanGenie-acceleration.git
cd PanGenie-acceleration
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4 --target PanGenie PanGenie-index tests
build/src/PanGenie --version
(cd build && ctest --output-on-failure && TRIAL_IO=7 ctest --output-on-failure)
```

若只需要 C++ 版，可在独立构建目录配置 `-DPANGENIE_ACCELERATION=OFF`。此时版本输出带有 `C++ only`，环境变量不会启用加速。

Rust 解压路径适用于本地可定位的 gzip/BGZF 文件，要求 BGZF 末尾有结束块。使用旧版 Conda 编译环境时，请确认目标系统库满足 Rust 的运行时要求。若链接报 `getauxval` 未定义，优先更新编译器的 sysroot，或在匹配的 Linux 环境构建。也可用 `cargo build --manifest-path rust/Cargo.toml --release --locked` 单独构建，在 CMake 配置时用 `-DPGIO_LIBRARY=/absolute/path/to/libpgio.a` 指定同一目标平台的库。

### 预建索引和逐样品分型

将下方示例路径替换为自己的输入。相同参考序列、单倍型面板及索引参数可以复用索引。每个样品使用不同的输出前缀。

```bash
build/src/PanGenie-index -r reference.fa -v panel.vcf -o panel
TRIAL_IO=7 build/src/PanGenie -f panel \
  -i "sample_R1.fq.gz sample_R2.fq.gz" -s sample -o sample \
  -j 32 -t 1 -u -I
```

`-i` 接收一个带引号的路径列表。默认输出 `sample_genotyping.vcf.gz`，`-I` 同时创建 `.csi`。省略 `-I` 可跳过 CSI。使用 `-V` 可写出纯文本 VCF，请不要同时指定 `-I`。请先用自己的代表性样品与单流输出比对，再决定批量运行参数。

### 版权和引用

上游版权归 Jana Ebler 所有。研究中使用 PanGenie 时请引用[原始论文](#citation)，建议另行记录本分支的提交号、编译设置和 `TRIAL_IO` 取值。再分发时请保留[原始 MIT 许可](LICENSE.md)及版权声明。

## English

This unofficial fork of [PanGenie by Jana Ebler and colleagues](https://github.com/eblerjana/pangenie) is based on upstream commit [32c65e8](https://github.com/eblerjana/pangenie/commit/32c65e8ae47bbef3efec2d8ed01ea787cdf5d9ef). It keeps the upstream graph index and HMM genotyping algorithm. Rust decompresses paired input files in parallel and prefetches data through bounded queues. The program writes BGZF-compressed VCF and can also create a CSI index.

**Enable acceleration** by setting `TRIAL_IO=7` at runtime. The default build includes Rust support. Leaving the variable unset or setting `TRIAL_IO=0` selects the single-stream C++ reader.

### Benchmark results

[Detailed report in Chinese](BENCHMARKS.md) · [Anonymized counts](counts.tsv) · [Copyright and dependencies](NOTICE.md) · [MIT license](LICENSE.md)

| Test scope | Result |
|---|---|
| Baseline `v4.2.2-fork.2`, seven samples on chr01 | 1,505,421 of 1,530,730 genotypes matched the truth set (98.3466%) |
| Experimental mode 7, one sample on chr01 | Mean elapsed time fell from 606.24 s with the single-stream reader to 426.77 s with mode 7 (29.60% reduction) |
| Six runs of experimental mode 7 on that sample | Every compressed VCF was byte-for-byte identical to the baseline output |

The pooled accuracy counts missing calls as mismatches. Timing covers loading a prebuilt index, reading, counting, genotyping and writing the compressed VCF and CSI. It excludes initial index construction and scoring.

The source candidate `v4.2.2-acceleration.1-rc.1` fixes an error on repeated reads at end of file. The figures above come from earlier builds. Multi-sample regression testing and whole-genome benchmarks for the candidate are still pending.

### Build on Linux

Install CMake 3.16+, a C++20 compiler, pkg-config, Jellyfish 2.2.10 development files (`jellyfish-2.0`), cereal, zlib, and a recent stable Rust toolchain with Cargo. The `-I` option requires `bcftools`. Cargo needs network access or a local cache of the versions pinned in [Cargo.lock](rust/Cargo.lock).

```bash
git clone https://github.com/polchan/PanGenie-acceleration.git
cd PanGenie-acceleration
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel 4 --target PanGenie PanGenie-index tests
build/src/PanGenie --version
(cd build && ctest --output-on-failure && TRIAL_IO=7 ctest --output-on-failure)
```

For a C++-only build, configure a separate build directory with `-DPANGENIE_ACCELERATION=OFF`. The version string will include `C++ only`. This build ignores `TRIAL_IO`.

The Rust reader expects seekable local gzip or BGZF files. BGZF files must include the EOF block. If an older Conda toolchain reports an undefined `getauxval` symbol, update its sysroot or build in a compatible Linux environment. To build the Rust library separately, run `cargo build --manifest-path rust/Cargo.toml --release --locked` and pass `-DPGIO_LIBRARY=/absolute/path/to/libpgio.a` to CMake. Both builds must target the same platform.

### Build the index once and genotype each sample

Replace the example paths with your own. Reuse the index while the reference, haplotype panel and indexing parameters remain unchanged. Choose a distinct output prefix for each sample.

```bash
build/src/PanGenie-index -r reference.fa -v panel.vcf -o panel
TRIAL_IO=7 build/src/PanGenie -f panel \
  -i "sample_R1.fq.gz sample_R2.fq.gz" -s sample -o sample \
  -j 32 -t 1 -u -I
```

Pass both input paths to `-i` as one quoted argument. The example writes `sample_genotyping.vcf.gz` and its `.csi` index. Omit `-I` to skip indexing. Use `-V` alone for plain VCF. Compare the accelerated and single-stream outputs on a representative sample before scaling up.

### Citation

Please cite Ebler et al., [*Pangenome-based genome inference allows efficient and accurate genotyping across a wide spectrum of variant classes*](https://doi.org/10.1038/s41588-022-01043-w), Nature Genetics 54, 518–525 (2022). For reproducibility, record the fork commit, build settings and `TRIAL_IO` value.

Copyright (c) 2020 Jana Ebler. Retain the original copyright notice and [MIT license](LICENSE.md) when redistributing the software. See [NOTICE.md](NOTICE.md) for fork contributions and third-party terms.
