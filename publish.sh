#!/bin/bash

# 脚本名称：publish
# 功能：切换Xcode路径后执行gradle发布（支持--local参数），完成后恢复原路径
# 使用方式：
#   发布到远程：./publish <version>
#   发布到本地：./publish <version> --local

# ====================== 第一步：参数解析与校验 ======================
# 初始化变量
VERSION=""
PUBLISH_TASK="publish"  # 默认执行publish

# 解析参数
for arg in "$@"; do
    if [[ "$arg" == "--local" ]]; then
        PUBLISH_TASK="publishToMavenLocal"
    else
        VERSION="$arg"
    fi
done

# 检查版本号是否传入
if [ -z "$VERSION" ]; then
    echo "错误：请传入版本号参数！"
    echo "使用方式："
    echo "  发布到远程：./publish <version>"
    echo "  发布到本地：./publish <version> --local"
    echo "示例："
    echo "  ./publish 1.0.0"
    echo "  ./publish 1.0.0 --local"
    exit 1
fi

# ====================== 第二步：核心逻辑 ======================
# 1. 获取并保存当前xcode-select路径
echo "🔍 正在获取当前Xcode路径..."
ORIGINAL_XCODE_PATH=$(xcode-select -p)
if [ $? -ne 0 ]; then
    echo "错误：获取当前Xcode路径失败！请检查xcode-select是否正常。"
    exit 1
fi
echo "✅ 当前Xcode路径已保存：$ORIGINAL_XCODE_PATH"

# 定义目标Xcode路径
TARGET_XCODE_PATH="/Applications/Xcode_15.4.app/Contents/Developer"

# 检查当前路径是否已是目标路径，标记是否需要切换
NEED_SWITCH=true
if [ "$ORIGINAL_XCODE_PATH" = "$TARGET_XCODE_PATH" ]; then
    NEED_SWITCH=false
    echo "\nℹ️ 当前Xcode路径已是15.4版本路径，无需切换"
fi

# 2. 切换到指定Xcode路径（仅当需要时执行）
if [ "$NEED_SWITCH" = true ]; then
    echo "\n🔄 正在切换Xcode路径到：$TARGET_XCODE_PATH"
    sudo xcode-select -s "$TARGET_XCODE_PATH"
    if [ $? -ne 0 ]; then
        echo "错误：切换Xcode路径失败！请检查目标路径是否存在。"
        exit 1
    fi
    # 打印切换后的实际Xcode路径，验证切换结果
    echo "✅ Xcode路径切换完成，当前实际路径：$(xcode-select -p)"
fi

# 3. 执行gradle发布命令（根据参数选择任务）
echo "\n🚀 开始执行发布命令：./gradlew $PUBLISH_TASK -Dversion=$VERSION"
./gradlew \
  -PdeployVersion=$VERSION \
  -Pbuild.number=$VERSION \
  -PdefaultSnapshotVersion=$VERSION \
  -Pkotlin.native.enabled=true \
  -Pteamcity=true \
  --stacktrace \
  --no-daemon \
  $PUBLISH_TASK  # 动态选择发布任务
PUBLISH_EXIT_CODE=$?  # 保存发布命令的退出码

# 4. 恢复原Xcode路径（仅当之前切换过才执行，无论发布成功/失败）
if [ "$NEED_SWITCH" = true ]; then
    echo "\n🔙 正在恢复原Xcode路径：$ORIGINAL_XCODE_PATH"
    sudo xcode-select -s "$ORIGINAL_XCODE_PATH"
    if [ $? -ne 0 ]; then
        echo "警告：恢复Xcode路径失败！请手动执行：sudo xcode-select -s $ORIGINAL_XCODE_PATH"
    else
        # 恢复后打印路径，确认恢复成功
        echo "✅ 原Xcode路径已恢复，当前实际路径：$(xcode-select -p)"
    fi
fi

# ====================== 第三步：结果处理 ======================
if [ $PUBLISH_EXIT_CODE -eq 0 ]; then
    echo "\n🎉 发布成功！版本：$VERSION，任务：$PUBLISH_TASK"
    exit 0
else
    echo "\n❌ 发布失败！版本：$VERSION，任务：$PUBLISH_TASK"
    exit $PUBLISH_EXIT_CODE
fi