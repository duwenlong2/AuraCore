# 符号链接（Symlink）+ 路径排查完整教程

## 一、为什么用符号链接？

Arduino IDE 只能在 `libraries/` 目录下找到库文件。用符号链接可以把 `AuraCore` "挂"到那个目录下，**不需要复制文件**。你在 VS Code 里改了源码，Arduino IDE 打开就是最新的。

---

## 二、第一步：找到你的 Arduino 草稿本路径

Arduino IDE 从**草稿本目录**下的 `libraries/` 文件夹加载用户库。如果路径搞错了，库放进去也看不见。

### 方法：查看 arduino-cli 配置

Arduino IDE 2.x 的底层是 `arduino-cli`，它的配置文件在这里：

```powershell
Get-Content "$env:USERPROFILE\.arduinoIDE\arduino-cli.yaml"
```

输出示例：

```yaml
directories:
    user: c:\Users\qaz21\OneDrive\文档\Arduino    ← 这就是草稿本路径！
```

重点看 `directories.user` 这一行，它就是 Arduino IDE 的草稿本目录。  
库要放到这个目录下的 `libraries/` 文件夹里。

### ⚠️ 常见坑：OneDrive 接管了「文档」文件夹

很多人电脑的 `Documents` 实际被重定向到了 OneDrive：

| 你以为的路径 | 实际路径 |
|-------------|---------|
| `C:\Users\xxx\Documents\Arduino` | `C:\Users\xxx\OneDrive\文档\Arduino` |

这会导致你用 `%USERPROFILE%\Documents` 建链接时，库放到了**错误的位置**，IDE 根本看不到。

**判断方法**——执行下面两个命令：

```powershell
# 看看 arduino-cli.yaml 里的路径
Select-String "user:" "$env:USERPROFILE\.arduinoIDE\arduino-cli.yaml"

# 对比一下
echo "CLI配置的路径:"
$env:USERPROFILE
echo ""
echo "当前用户的 Documents:"
[Environment]::GetFolderPath("MyDocuments")
```

如果两个路径不一致（比如一个是 `OneDrive\文档`，一个是 `Documents`），说明 OneDrive 在干扰。

---

## 三、第二步：找到正确的位置并建链接

### 1. 创建 libraries 目录（如果不存在）

```powershell
# 用 arduino-cli.yaml 里的路径替换下面的「你的草稿本路径」
New-Item -ItemType Directory -Path "你的草稿本路径\libraries"
```

例如：

```powershell
New-Item -ItemType Directory -Path "C:\Users\qaz21\OneDrive\文档\Arduino\libraries"
```

### 2. 建符号链接

```powershell
# 管理员权限运行
cmd /c mklink /J "你的草稿本路径\libraries\AuraCore" "D:\Codes\Aura\AuraCore"
```

例如：

```powershell
cmd /c mklink /J "C:\Users\qaz21\OneDrive\文档\Arduino\libraries\AuraCore" "D:\Codes\Aura\AuraCore"
```

参数说明：

| 部分 | 含义 |
|------|------|
| `cmd /c` | 调用 Windows 的 cmd 执行（mklink 是 cmd 命令） |
| `mklink /J` | 创建目录联接（junction） |
| 前半段路径 | 链接要放的位置（Arduino 库目录） |
| 后半段路径 | 链接指向的真实位置（AuraCore 源码所在处） |

成功后输出：

```
为 AuraCore <<===>> D:\Codes\Aura\AuraCore 创建的联接
```

### 3. 验证链接是否生效

```powershell
# 看文件列表
Get-ChildItem "C:\Users\qaz21\OneDrive\文档\Arduino\libraries\AuraCore"
# 应该能看到 src/ examples/ library.properties 等

# 看是不是链接
fsutil reparsepoint query "C:\Users\qaz21\OneDrive\文档\Arduino\libraries\AuraCore"
# 输出详细信息 → 是符号链接
# 输出 "不是一个重分析点" → 是普通目录
```

---

## 四、第三步：重启 IDE 并验证

1. 完全退出 Arduino IDE
2. 重新打开
3. **文件 > 示例 > AuraCore > helloworld**
4. 如果能打开示例，库安装成功

---

## 五、完整排查流程

把以上步骤串起来，一条龙：

```powershell
# 0. 以管理员运行 PowerShell

# 1. 查草稿本路径
Write-Output "=== Arduino 草稿本路径 ==="
Select-String "user:" "$env:USERPROFILE\.arduinoIDE\arduino-cli.yaml"

# 2. 看当前 libraries 目录
Write-Output "`n=== 当前 libraries 内容 ==="
Get-ChildItem "$env:USERPROFILE\Documents\Arduino\libraries" -ErrorAction SilentlyContinue
Get-ChildItem "$env:USERPROFILE\OneDrive\文档\Arduino\libraries" -ErrorAction SilentlyContinue

# 3. 删除旧的（如果存在）
Remove-Item -Recurse -Force "$env:USERPROFILE\Documents\Arduino\libraries\AuraCore" -ErrorAction SilentlyContinue
Remove-Item -Recurse -Force "$env:USERPROFILE\OneDrive\文档\Arduino\libraries\AuraCore" -ErrorAction SilentlyContinue

# 4. 建新链接（把下面的 OneDrive 路径换成你自己查到的）
New-Item -ItemType Directory -Path "C:\Users\qaz21\OneDrive\文档\Arduino\libraries" -ErrorAction SilentlyContinue
cmd /c mklink /J "C:\Users\qaz21\OneDrive\文档\Arduino\libraries\AuraCore" "D:\Codes\Aura\AuraCore"

# 5. 验证
Write-Output "`n=== 验证 ==="
Get-ChildItem "C:\Users\qaz21\OneDrive\文档\Arduino\libraries\AuraCore"
fsutil reparsepoint query "C:\Users\qaz21\OneDrive\文档\Arduino\libraries\AuraCore"
```

---

## 常见问题

### Q: 提示「没有足够权限」

以**管理员身份**运行 PowerShell：右键开始菜单 → Windows PowerShell (管理员)。

### Q: 我怎么知道我的草稿本路径？

看 `arduino-cli.yaml` 里 `directories.user` 那一行：

```powershell
Select-String "user:" "$env:USERPROFILE\.arduinoIDE\arduino-cli.yaml"
```

### Q: `%USERPROFILE%` 是什么？

Windows 环境变量，自动替换为当前用户目录，如 `C:\Users\qaz21`。

### Q: 我换了电脑，AuraCore 路径变了怎么办？

把新建命令的后半段路径改成你新电脑上的位置即可。

### Q: Arduino IDE 里还是看不到示例？

1. 确认链接已建好（`fsutil` 验证）
2. 完全退出 IDE 再重开（不是关窗口，是退出进程）
3. 先选好开发板（工具 > 开发板 > ESP32C3 Dev Module）
4. 再去文件 > 示例里找
