# 生成 LVGL v8.3 4bpp 抗锯齿中文字体（微软雅黑，零外部依赖）
# 运行方式：powershell -ExecutionPolicy Bypass -File tools/gen_lvgl_zh_font.ps1

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

$Root = Split-Path -Parent $PSScriptRoot
$OutDir = Join-Path $Root "src\ui"

# 涵盖全部工业视觉质检 HMI 文案、状态、表格、系统诊断、日志与常用标点
$ZhCharsRaw = @"
边缘视觉质检终端智能工业自动化产线设备运行状态监控面板
实时检测单次连续开启关闭触发停止启动暂停重置刷新清零
模式相机样本本地切换输入源帧率耗时平均峰值延迟队列
配方产品型号版本切换加载更新保存成功失败错误警告提示
总计总数良品不良合格不合格待机就绪正常异常告警消音
良率统计进度实时画面结果明细历史记录系统运维日志
编号时间判定原因详情项规则类型均值灰度模板匹配颜色
面积轮廓边缘定位偏移阈值范围实测通过未通过无数据
工单号操作员班次白班夜班点击输入确认取消返回全部
仅看导出报表路径已保存空间磁盘网络在线离线看门狗
喂狗心跳线程存活内存温度版本升级检查最新重启回滚
硬件串口触摸屏实体按键蜂鸣器指示灯亮灭打开未检测到
正在初始化加载中请稍候连接断开数据写入丢弃缓冲
主板芯片焊点引脚字符丝印标识位置尺寸缺陷外观检出
一二三四五六七八九十百千万零年月日时分秒毫秒次条个张
的了是在有和与或及为中上下左右前后内外高低大小长短
，。：；！？（）【】《》、·—…“”‘’℃％＋－×÷
"@

# 收集去重排序后的非 ASCII 字符（基础词库 + 自动扫描 src/ 下全部源码中文字符，保证零漏字）
$zhSet = New-Object System.Collections.Generic.HashSet[int]
foreach ($ch in $ZhCharsRaw.ToCharArray()) {
    $cp = [int][char]$ch
    if ($cp -gt 0x7E) {
        [void]$zhSet.Add($cp)
    }
}
Get-ChildItem -Path (Join-Path $Root "src") -Recurse -Include *.cpp,*.h | ForEach-Object {
    $txt = [System.IO.File]::ReadAllText($_.FullName, [System.Text.Encoding]::UTF8)
    foreach ($ch in $txt.ToCharArray()) {
        $cp = [int][char]$ch
        if (($cp -ge 0x3000 -and $cp -le 0x303F) -or ($cp -ge 0x4E00 -and $cp -le 0x9FFF) -or ($cp -ge 0xFF00 -and $cp -le 0xFFEF)) {
            [void]$zhSet.Add($cp)
        }
    }
}
$zhList = New-Object System.Collections.Generic.List[int]
foreach ($cp in $zhSet) { [void]$zhList.Add($cp) }
$zhList.Sort()

function Generate-LvglFont {
    param(
        [string]$FontName,
        [int]$PxSize,
        [bool]$IsBold,
        [string]$FallbackName,
        [string]$OutPath
    )

    $style = if ($IsBold) { [System.Drawing.FontStyle]::Bold } else { [System.Drawing.FontStyle]::Regular }
    $font = New-Object System.Drawing.Font("Microsoft YaHei", $PxSize, $style, [System.Drawing.GraphicsUnit]::Pixel)

    $canvasW = [int]([Math]::Ceiling($PxSize * 2.2))
    $canvasH = [int]([Math]::Ceiling($PxSize * 2.2))
    $lineH = [int]([Math]::Ceiling($PxSize * 1.25))
    $baseLine = [int]([Math]::Ceiling($PxSize * 0.22))

    $bmp = New-Object System.Drawing.Bitmap($canvasW, $canvasH, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.TextRenderingHint = [System.Drawing.Text.TextRenderingHint]::AntiAliasGridFit
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::HighQuality
    $sf = [System.Drawing.StringFormat]::GenericTypographic.Clone()
    $sf.FormatFlags = $sf.FormatFlags -bor [System.Drawing.StringFormatFlags]::MeasureTrailingSpaces

    $allCps = New-Object System.Collections.Generic.List[int]
    for ($c = 0x20; $c -le 0x7E; $c++) { [void]$allCps.Add($c) }
    foreach ($c in $zhList) { [void]$allCps.Add($c) }

    $bitmaps = New-Object System.Collections.Generic.List[byte]
    $glyphDscs = New-Object System.Collections.Generic.List[string]
    # glyph_id 0 保留
    [void]$glyphDscs.Add("    {.bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0}")

    $drawOriginY = [int]([Math]::Floor(($canvasH - $lineH) / 2))

    foreach ($cp in $allCps) {
        $s = [char]$cp
        $g.Clear([System.Drawing.Color]::Black)
        $g.DrawString($s, $font, [System.Drawing.Brushes]::White, 2, $drawOriginY, $sf)

        $sz = $g.MeasureString($s, $font, 1000, $sf)
        $advPx = [double]$sz.Width
        if ($cp -eq 0x20) {
            $advPx = [Math]::Max($PxSize * 0.35, $advPx)
        } elseif ($cp -gt 0x7E) {
            $advPx = [Math]::Max($PxSize * 1.0, $advPx)
        } else {
            $advPx = [Math]::Max(2.0, $advPx)
        }

        # 扫描真实墨迹边界
        $minX = $canvasW; $maxX = -1; $minY = $canvasH; $maxY = -1
        for ($y = 0; $y -lt $canvasH; $y++) {
            for ($x = 0; $x -lt $canvasW; $x++) {
                $px = $bmp.GetPixel($x, $y)
                if ($px.R -ge 16) {
                    if ($x -lt $minX) { $minX = $x }
                    if ($x -gt $maxX) { $maxX = $x }
                    if ($y -lt $minY) { $minY = $y }
                    if ($y -gt $maxY) { $maxY = $y }
                }
            }
        }

        $advW16 = [int]([Math]::Round($advPx * 16.0))
        if ($maxX -lt $minX) {
            # 空白字符
            [void]$glyphDscs.Add("    {.bitmap_index = $($bitmaps.Count), .adv_w = $advW16, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0}")
            continue
        }

        $bw = $maxX - $minX + 1
        $bh = $maxY - $minY + 1
        $ofsX = $minX - 2
        if ($ofsX -lt -120) { $ofsX = -120 }
        if ($ofsX -gt 120) { $ofsX = 120 }
        # LVGL ofs_y = (lineH - baseLine) - (maxY - drawOriginY + 1)
        $ofsY = ($lineH - $baseLine) - ($maxY - $drawOriginY + 1)
        if ($ofsY -lt -120) { $ofsY = -120 }
        if ($ofsY -gt 120) { $ofsY = 120 }

        $bmpIdx = $bitmaps.Count
        $curByte = 0
        $highNibble = $true
        for ($y = $minY; $y -le $maxY; $y++) {
            for ($x = $minX; $x -le $maxX; $x++) {
                $val = [int]([Math]::Round($bmp.GetPixel($x, $y).R / 17.0))
                if ($val -gt 15) { $val = 15 }
                if ($highNibble) {
                    $curByte = ($val -shl 4)
                    $highNibble = $false
                } else {
                    $curByte = $curByte -bor $val
                    [void]$bitmaps.Add([byte]$curByte)
                    $curByte = 0
                    $highNibble = $true
                }
            }
        }
        if (-not $highNibble) {
            [void]$bitmaps.Add([byte]$curByte)
        }

        [void]$glyphDscs.Add("    {.bitmap_index = $bmpIdx, .adv_w = $advW16, .box_w = $bw, .box_h = $bh, .ofs_x = $ofsX, .ofs_y = $ofsY}")
    }

    $g.Dispose()
    $bmp.Dispose()
    $font.Dispose()

    # 将非 ASCII 码点按 65000 跨度拆分为 sparse tiny cmap，防止 uint16_t 溢出
    $zhStart = $zhList[0]
    $zhEnd = $zhList[$zhList.Count - 1]
    $zhSpan = $zhEnd - $zhStart + 1

    $sb = New-Object System.Text.StringBuilder
    [void]$sb.AppendLine("// 自动生成的 LVGL v8.3 4bpp 抗锯齿中文字体 ($FontName, ${PxSize}px)")
    [void]$sb.AppendLine('#include "lvgl.h"')
    [void]$sb.AppendLine("")
    [void]$sb.AppendLine("static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap[] = {")
    for ($i = 0; $i -lt $bitmaps.Count; $i += 16) {
        $end = [Math]::Min($i + 15, $bitmaps.Count - 1)
        $line = "    " + (($i..$end | ForEach-Object { "0x{0:x2}" -f $bitmaps[$_] }) -join ", ") + ","
        [void]$sb.AppendLine($line)
    }
    [void]$sb.AppendLine("};")
    [void]$sb.AppendLine("")
    [void]$sb.AppendLine("static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc[] = {")
    [void]$sb.AppendLine(($glyphDscs -join ",`n"))
    [void]$sb.AppendLine("};")
    [void]$sb.AppendLine("")
    [void]$sb.AppendLine("static const uint16_t unicode_list_zh[] = {")
    for ($i = 0; $i -lt $zhList.Count; $i += 12) {
        $end = [Math]::Min($i + 11, $zhList.Count - 1)
        $line = "    " + (($i..$end | ForEach-Object { "0x{0:x4}" -f ($zhList[$_] - $zhStart) }) -join ", ") + ","
        [void]$sb.AppendLine($line)
    }
    [void]$sb.AppendLine("};")
    [void]$sb.AppendLine("")
    [void]$sb.AppendLine("static const lv_font_fmt_txt_cmap_t cmaps[] = {")
    [void]$sb.AppendLine("    {")
    [void]$sb.AppendLine("        .range_start = 0x20, .range_length = 95, .glyph_id_start = 1,")
    [void]$sb.AppendLine("        .unicode_list = NULL, .glyph_id_ofs_list = NULL, .list_length = 0,")
    [void]$sb.AppendLine("        .type = LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY")
    [void]$sb.AppendLine("    },")
    [void]$sb.AppendLine("    {")
    [void]$sb.AppendLine("        .range_start = 0x$($zhStart.ToString('x4')), .range_length = $zhSpan, .glyph_id_start = 96,")
    [void]$sb.AppendLine("        .unicode_list = unicode_list_zh, .glyph_id_ofs_list = NULL, .list_length = $($zhList.Count),")
    [void]$sb.AppendLine("        .type = LV_FONT_FMT_TXT_CMAP_SPARSE_TINY")
    [void]$sb.AppendLine("    }")
    [void]$sb.AppendLine("};")
    [void]$sb.AppendLine("")
    [void]$sb.AppendLine("static lv_font_fmt_txt_glyph_cache_t cache;")
    [void]$sb.AppendLine("static const lv_font_fmt_txt_dsc_t font_dsc = {")
    [void]$sb.AppendLine("    .glyph_bitmap = glyph_bitmap,")
    [void]$sb.AppendLine("    .glyph_dsc = glyph_dsc,")
    [void]$sb.AppendLine("    .cmaps = cmaps,")
    [void]$sb.AppendLine("    .kern_dsc = NULL,")
    [void]$sb.AppendLine("    .kern_scale = 0,")
    [void]$sb.AppendLine("    .cmap_num = 2,")
    [void]$sb.AppendLine("    .bpp = 4,")
    [void]$sb.AppendLine("    .kern_classes = 0,")
    [void]$sb.AppendLine("    .bitmap_format = 0,")
    [void]$sb.AppendLine("    .cache = &cache")
    [void]$sb.AppendLine("};")
    [void]$sb.AppendLine("")
    [void]$sb.AppendLine("const lv_font_t $FontName = {")
    [void]$sb.AppendLine("    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,")
    [void]$sb.AppendLine("    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,")
    [void]$sb.AppendLine("    .line_height = $lineH,")
    [void]$sb.AppendLine("    .base_line = $baseLine,")
    [void]$sb.AppendLine("    .subpx = LV_FONT_SUBPX_NONE,")
    [void]$sb.AppendLine("    .underline_position = -2,")
    [void]$sb.AppendLine("    .underline_thickness = 1,")
    [void]$sb.AppendLine("    .dsc = &font_dsc,")
    [void]$sb.AppendLine("    .fallback = &$FallbackName")
    [void]$sb.AppendLine("};")

    [System.IO.File]::WriteAllText($OutPath, $sb.ToString(), (New-Object System.Text.UTF8Encoding($false)))
    Write-Host "Generated $FontName ($($allCps.Count) glyphs, bitmap=$($bitmaps.Count) bytes) -> $OutPath"
}

Write-Host "Unique CJK/symbol glyphs: $($zhList.Count)"
Generate-LvglFont -FontName "font_zh_14" -PxSize 14 -IsBold $false -FallbackName "lv_font_montserrat_14" -OutPath (Join-Path $OutDir "font_zh_14.c")
Generate-LvglFont -FontName "font_zh_16" -PxSize 16 -IsBold $false -FallbackName "lv_font_montserrat_16" -OutPath (Join-Path $OutDir "font_zh_16.c")
Generate-LvglFont -FontName "font_zh_22" -PxSize 22 -IsBold $true  -FallbackName "lv_font_montserrat_24" -OutPath (Join-Path $OutDir "font_zh_22.c")
