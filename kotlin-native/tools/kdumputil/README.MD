# 介绍
这个工具是把 kdump 转换为 hprof 的工具，详情可看：https://youtrack.jetbrains.com/issue/KT-68544
# 运行方式
```bash
# kdumputil print kdump <file>
# kdumputil print hprof <file>
# kdumputil convert kdump <file> hprof <file>
./gradlew :kotlin-native:tools:kdumputil:run --args="convert kdump /Users/bytedance/Downloads/dump.kdump hprof /Users/bytedance/Downloads/dump.hprof"
```

