# PocketJS 图片目录说明（仿 SiFli `watch` 例程结构）

- `ui/assets/ezip/`：把 `.png` 放这里，执行 `./build.sh` 会**自动 EZIP 压缩**，在 TSX 里直接写 `<Image src="assets/ezip/xxx.png" />` 即可由 SF32LB57 `EZIP → EPIC` 硬件直解。
- `ui/assets/no_ezip/`：放这里会**保持不压缩**，在 TSX 里写 `<Image src="assets/no_ezip/xxx.png" />`。
- 宽高需为 2 的幂（最大 512，如 `32×32`、`64×64`、`128×128`、`256×128`、`512×256`）；`ui/images.json` 可选，不填也能自动识别透明通道并压缩。
