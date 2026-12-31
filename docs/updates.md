# Alpha RAW Viewer 更新发布

## 客户端约定

客户端通过 WinHTTP 从固定的 `https://www.letmeseesee.cn/alpharawviewer/latest.json` 读取正式版清单，不接受重定向或清单指定的外部 URL。按主、次、补丁三段数字判断新旧。下载文件名由版本号及当前目录的安装类型生成。只有当前目录与本用户的 Inno Setup 卸载记录相符时，才会调用安装向导。存在卸载文件但记录不符时停止升级。便携版通过副本等待主进程退出，再替换清单允许的程序文件。

清单是无 BOM、无尾部换行的 UTF-8 文件。顶层依次为 `signature` 和 `release`。对原始 release 对象的 UTF-8 字节进行 ECDSA P-256 / SHA-256 签名，签名为 IEEE P1363 的 64 字节小写十六进制串。签名覆盖产品、版本、日期、更新说明和两个发行包各自的大小、SHA-256。不要在代理或部署时重排 JSON。客户端限制清单 32 KiB，单包 64 MiB。

## 发布步骤

1. 同步更新 CMake 版本、使用说明、维护日志和测试脚本默认包名。变更便携版文件布局前先检查 `src/update_apply.cpp` 中旧版客户端的允许列表，旧客户端遇到陌生文件会停止替换。
2. 运行构建、测试和打包流程，准备同版 ZIP、Setup、两个校验文件和解压目录。在发布电脑的 PowerShell 7 中执行以下命令，替换更新说明和站点路径。

```powershell
$site = 'D:\letmeseesee'
.\tools\publish-update.ps1 -Site $site -Notes "本版更新说明"
.\build\win64\alpha_update_tests.exe $site
```

3. 更新站点部署白名单。确认首页、产品页、清单与包的版本一致后，整体上传并校验。先保证下载可用，再切换站点目录。已经发布的文件名对应固定内容，修复请递增版本。保留旧版目录供回退。
4. 上线后运行 `alpha_update_tests.exe --online`。该命令通过客户端的真实网络路径下载并验证两种文件，不安装。线上回退不会触发客户端降级。

## 密钥保管

发布私钥位于发布电脑当前用户的 Windows CNG 密钥存储，名称为 `AlphaRawViewer.Updates.1`，使用 Microsoft Software Key Storage Provider。工程及站点构建脚本只含公钥。密钥允许加密导出。请在重装系统或迁移账户前使用受保护的加密备份，并在独立受控环境验证还原。不得把私钥、备份或口令提交到仓库或放入网站。更换密钥前需要先用旧密钥发布信任新公钥的过渡版本。失去原密钥后，存量客户端将无法验证以新密钥签署的更新，需要手动迁移。

此签名只验证应用内更新。Windows Authenticode 签名需要另行配置。
