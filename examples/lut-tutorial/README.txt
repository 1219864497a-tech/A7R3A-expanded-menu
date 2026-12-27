这是 docs\LUT-CONVERT-TUTORIAL.md 的演示素材（不是索尼官方 LUT）。

tutorial-warm.cube  17×17×17 示例暖调，由 make_demo_cube.py 的公式生成。
looks.json          把 look 的菜单显示名设为 "Tutorial Warm"（按 id 匹配）。
make_demo_cube.py   重新生成 tutorial-warm.cube；改 look() 里的公式即可做别的练习。

教程里用显式路径转换这个文件夹，例如（在仓库根目录执行）：
  python -u tools\convert_cube_luts.py examples\lut-tutorial --out build\lut-tutorial-out --name TutorialWarm --jobs 1

正式做自己的 look 建议 33×33×33；做法与坑见 docs\LUT-AUTHORING.md。
