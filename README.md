# 拆接搭接片时保住回程许可

## 资料口径

坐标以场地西南角为原点。`sheet_siemens` 是二维截面的等效面电导，分区内恒定。注流在以所列坐标和半径界定的圆盘上均匀分布。闭合搭接片时，对应矩形是表内给定电位的等势边界；打开搭接片时该矩形内按普通土体看待。

`touch_potential_v` 为该步道端设备电位，第一段坐标为步道入口，第二段是出口。跨步电压是在同一线段内沿步行方向、相距 `step_length_m` 的两点电位差的绝对值。接触电压在步道终点以设备到地面的电位差绝对值计算。返回路径中给定步道段按列出的编号连接，编号表示现场通行段以及可交会的绝缘平台，无需按测线端点坐标相等来判断是否可换段。共用隔离平台同一时段每个只服务一组；回程若跨用平台，通行区间按对应来件的保护窗。候选配置在实际复核签发后才启用。

独立水平测线对应矩形左右侧定势、其余两侧绝缘，沿等宽分区中线采样。现场走道销项以工程人员实际交回的事件为准，候选配置与回程不要求同步提出。voltage-stations.csv 是竣工标定测线上独立的电位导出。

`data/station.json` 是设备及区域参数，`data/shift.json` 是一个交班案例，`data/calibration.json` 和 `data/reference.csv` 是不同于交班数据的独立标定记录。文件均为合成案例。有单位的参数在字段后缀或本说明中给出。记录时段左闭右开，时间原点按各工况的运行开始。观测跨界时按记录的物理时刻解释。标定表含 `case,time_s,location,value`，测量值与工况配套，不代表当班的作业结论。随目录的其它 CSV 保存对应初始采样或现场作业输入。

## 环境与资料检查

Linux x86-64，GCC 12、CMake 3.20 或以上。校准测线查看器读取指定工况，打印采样窗内一个位置的范围及最大幅度出现时刻。CTest 检查两个公开标定文件的观察入口。

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./build/inspect_curve data/reference.csv damp-soil 1
```

需要验证查看器的内存安全时，可用同一编译器构建带 AddressSanitizer 的可执行文件，再读取同一份测线。

工装允许计量人员在原窗口结束后递交延后的申请，另一个独立设备位在表中注明。smooth-domain 系列是全边定势的二维连续体标定件。沿 x 的线性偏压以 g V/10m 给定，非均匀分布项的第一半波在场地中心为 a V，稳态电流源由该连续标定值确定。

切换前已完成的测量按原配置保存。两组若同时站到资料标记的等电位等候位并确认新路，原路线的同一段保护可在切换时一起交给接续路线。仅一方同意时，两份原权利继续有效。仪表组的独立设备位接触门槛为工程来件实测限值；其在同一地块仍受当前电位与回程授权共同决定。

逐片断开按实际动作回执生效。隔离带内的试点电压换算到同一工作回路，设备测线支持对可能回路的交叉核对。固定源组编号、记录配置、采样/收到时刻和允许误差决定它是否支持下一次操作。状态摘要对中间配置与末态都分别给出读数。

过渡状态的 pad 1 是金属等势区，但相对于安全基准地还有接触电势，不能强置零。隔离试验对应有限被动接触曲线，正负电流方向以触点到地为正；读数误差、非整流工况和可用测试端点界定适用范围。合成材料给两种不同的现场夹紧状态和过期工况。

过渡触点的试验表口径为端电流与端电压，原先 0.5–1.5 A 的连续性测量无法区分同表两个夹紧状态。有效接触资料需要和同一物理阶段的场读取。若只能排除部分土体与注流状态，业务能够继续的操作由尚可解释独立仪表变化的全体状态共同决定。

设备模拟端独立保存搭接状态。设备端只处理一次命令与实际反馈，现场人员权限与电气资格由使用方自行核对。
```sh
./build/equipment_phase switch-state read
./build/equipment_phase switch-state change C01 action-1 1 2 moved
```
最后参数为独立操动示例，moved-no-reply 表示设备确实执行而回条丢失，stayed 表示设备没有移位。两者均返回 75，可另行读取真实阶段。创建文件前状态是 BASE、阶段 1；命令只允许一步拆接。

拆开 1 号片期间可能保留临时接地夹。T14/T16 为暂接夹实际存在时的状态，C14/C16 为已撤下它的状态。固定测线资料含多个同一土层模板、一致的仪表校零误差和负荷档位，不能挑选各处分别偏好的模型拼成一份许可。W21 e 路段局部差压另有 0.06 V 合并读数误差；0.25 V 是独立全线路标定指标。

双临时馈脚是同一块土体中的两个不同临时接触，qa9 使用另外标定的西、东接地带。组合电流来自同一只合流仪表，西东局部读数不能独自挑一个模型。托盘实际撤走包括地表金属本身，台位 D1/D4 区别哪片还在。两侧回程、等候和独立计量的签收见 crew-physical-presence.csv，后续按当前实际版本核对。三个相位可由独立台架录入，各自的路权、电气适用范围和拒绝由待开发程序验证。

同一开发入口中要区分回条里的电气开路与实体已撤。F4 左侧导体仍连续而外支路电流为零，端电位并没有预先设定；D4 左侧的金属已经离场。后续测线和 W29 接触位置均为现场独立记录，接触位 35.9 V 和现场误差采用设备包的当前值。性能以一次离线办理的墙钟衡量，来件里的秒数属于回放事件钟。

独立计量台命令为 meter_checkout 状态文件 read，或 meter_checkout 状态文件 checkout|return 凭证号 来源设备阶段 来件号 旧代次 新代次 moved|moved-no-reply|stayed。153.2 签收的是配置证据，154 实领另发生在计量台。原定时间耗尽后仍需实物和在位回程真实交回，单凭开关移位无法注销计量台的签认。台架只记真实收发，不替代许可检查。

qa9 在只收到合流读数时，现场仪表每次只能接受一个隔离测位。候选参见 selectable-pilot-window.json。用 pilot_portal 设备名字 arm 来件ID 站点ID，接着用 pilot_portal 设备名字 sample 来件ID 站点ID 此次查询的事件秒。只有被实际选中的站点可在自己的送达时刻被读回。验收台用 fixture-prepare 来件ID 数据表 痕迹分支设置设备，再只把端点和来件ID交给业务程序。原始表由验收台持有，可变换模拟测值或重命名台架来件；业务程序只能通过实际端点获取实时读数。工程人员负责选择可及、及时且有实际判别力的位置。台架也允许选择未获业务许可的测位来验证拦截，设备不会替应用许可。

同一组计量与回程办理中，一批替用的过渡夹有明确的沿厚度导热和温度敏感的压降标定。原始装置条件及测试时序见 clamp-live-thermal.json。夹面的温度、接地实际电流和两路当前试点必须互相支持。仅测两面不一定能恢复夹芯的当前热状态，夹具不可替代适用热记录。cooling_loop 使用与 equipment_phase 相同参数布局，接受 cool、interrupted、retired 三种实际动作，可单独查询。回放资料区分已生效和已送达，收到保护终止事件后，续办采用实际夹温和实际冷却。

过渡夹断面续办的两份原始测量包在生效时点包含厚度单元温度和同一压紧件身份，资产哈希以 LF 存储字节计算。冷却台端点、夹体断面和先前已发的通行凭证独立交付。装夹原始外表面测量以材料边界计，续办资料列的是单元中点及宽度。

双夹备用工况把同一冷套在两片夹上轮转。两片夹均沿厚度传热，各自和同一带地面的实际通电状态相联。一件正在执行的 W21 回程会占用前一档，只有实物归还才可发新井位。两份 288 s 的热资料是冷套仍在西侧的共同前序，不能从计划转移的名义温度接续。paired-cooling-reservation.json 指向新一笔还是原回程的证据，现场控制可把独立冷却台的档位置为 reassign-east，现有签出/签回台可为具体 W21 凭证读取实物确认。所有秒数为场站回放时钟。

末次的两个考试工位共用一个可降档设备，实际源台 source_level 与 equipment_phase 语法相同，从 keep-nameplate 的第 4 版起可受理 reduce-west 或 reduce-east。真正改变供电后，夹体沿原来的真实温度继续，不能拿降低后的场重新解释已办测量。资格属于当期工位及安全来件 guard，不由设备模拟器授权。分别记录保留的额定测试、后来可实际通过的两路和仍待核的记录。

同一源台和 W21/W41 续办可遇到经过试件标定的新贴地层。grade-lot-r3.json 给覆盖范围和独立两电极同步审计，轴向场强各用对应实测材料表，在测点约束下保守处理误差；分区域核对电流。表格横向样点间可作分段连续插值，外推要给无法覆盖的状态。挂牌的两个调流工况有各自真实台位与锁定测点区间，旧版场回条不得直接延长到这里。此分支的审计激励期间实测端压可作为两个等势端口的边界；与通常无外部调压的设备批分开核对。

同一 R3 操作还有西电极端压探头掉线的来件 grade-lot-r3-missing-west.csv。该情况下西板仍实装，独立回地总电流、东板电位、分区电流和来件能限制实际西板电位，但按旧票接地或开路都会错。指示牌隔离条件允许区间化求证。引用旧工单端压不满足当前资格。

次班存在一次实际撤开临时贴地层的办理。grade_cordon 与 equipment_phase 共享参数顺序；初始 covering 第 7 版，只能一令改变物理贴地层状态，或随后确认测线。下一张准入要读取物理是否已撤与对应地面巡测记录。拆除前先独立确认 W21 的实际人，从外侧隔离处办，上一班或上个覆层的数值不能作为新来件的证明。变更发生在独立验收隔离时段，固定的源端和西回地总流仍须复核。

最新巡测确认独立保存料卷真实在位状态。即使两分支都进入 survey-accepted，下一站还可区分实际 covering 和 rolled。

## 离线许可工具 `permit_tool`

`permit_tool` 是本工程新增的 C++20 离线许可工具，核心实现位于 `include/permit/` 与 `src/`：

- `model.*`：384×256 单元二维面电导有限体积求解、跨土壤接缝调和平均与法向电流守恒、定势边/零势搭接片/圆盘注流、线雅可比预条件 CG、步道跨步电压和终点接触电压。
- `engine.*`：标定收敛、单配置风险分析、可及/及时/有判别力试点选择。
- `shift.*`：24 份候选配置批量核对、土体模板×西电流×共同探头零偏的证据包络、班组时窗、物理在场、共享隔离平台容量和时序交接。
- `ledger.*`：同一配置身份下的 `submit-config → confirm-config → activate-config → issue → return → query` 持久台账；回条/时窗到期不会自动释放占用。
- `continuation.*`：资产 SHA-256、过渡触点 I-V 曲线与同阶段回条校核、零电流/实体撤板区分、单夹/双夹热履历、冷却转移事件、降档授权与实测源台、R3 新地层和西探头掉线、贴地层撤去分支、计量台状态。

构建与测试：

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j2
ctest --test-dir build --output-on-failure
```

常用入口：

```sh
# 解析分层标定件、光滑连续件、参考线误差、二阶收敛和分区电流账
./build/permit_tool calibrate --data-dir data --json /tmp/calibration.json

# 单个配置的 64 段步道风险；C16 自动从 data/shift.json 读取 open_bonds
./build/permit_tool analyze --station data/station.json --config C16 \
  --json /tmp/c16.json

# 24 份候选配置并行核对（默认 2 个工作线程，适合两核验收机）
./build/permit_tool batch --station data/station.json --shift data/shift.json \
  --threads 2 --tolerance 1e-5 --json /tmp/batch.json

# 在 145.5 s 选择能在 148.4 s 前回报且能区分 series-p/q 的唯一有效测位
./build/permit_tool pilot-select \
  --window data/selectable-pilot-window.json --now 145.5 --deadline 148.4 \
  --json /tmp/pilot.json

# 交班全量审计：24 配置、证据假设、检查点、平台冲突、试点选择
./build/permit_tool shift-report --shift data/shift.json --data-dir data \
  --presence-case paired-accepted --now 148.4 --json /tmp/shift.json

# 热记录哈希、冷却/降档/R3/贴地层续办证据
./build/permit_tool continuation-report --data-dir data \
  --retirement-branch actual-lift --json /tmp/continuation.json
```

台账示例（风险不满足或共享平台被占用时 `issue` 返回 4，不产生许可）：

```sh
L=/tmp/ledger.json
./build/permit_tool ledger init --state "$L"
./build/permit_tool ledger submit-config --state "$L" \
  --identity QX334/C16 --config C16 --shift data/shift.json --at 95
./build/permit_tool ledger confirm-config --state "$L" \
  --identity QX334/C16 --station data/station.json --tolerance 1e-5 --at 138
./build/permit_tool ledger issue --state "$L" --identity QX334/C16 \
  --station data/station.json --shift data/shift.json \
  --crew qa-west --routes W52 --window 140,238 --at 144
./build/permit_tool ledger return --state "$L" --permit-id P-1 \
  --crew qa-west --identity QX334/C16 --at 238 \
  --evidence crew-physical-presence.csv:paired-accepted:qa-west:238.1
./build/permit_tool ledger query --state "$L" --active-only
```

`tests/ledger_flow.sh`、`tests/pilot_flow.sh`、`tests/meter_flow.sh` 已加入 CTest，分别覆盖拒绝/替代路线/交回、真实 `pilot_portal` 端点取数和 `meter_checkout` 回条身份核对。

数值口径说明：跨步电压沿步道以 5 mm 扫描并直接计算相距 `step_length_m` 的两点；接触电压为 `|touch_potential_v - 步道出口地面电势|`。W21 的 0.06 V 合并差压带和 W29 的 0.06 V 接触测量带按保守上限计入。证据枚举只保留能在共同零偏区间内同时解释该工况全部适用测点的“土体模板+电流”组合；每条许可必须在所有保留状态下满足限值。柜旁单点合格不会推出另一条回程合格，低电位柜旁读数也不能证明另一端触点状态。

本机 Release 验收中，`permit_calibration` 对 `reference.csv` 的最大绝对误差远低于 0.25 V，分层电流账误差低于 0.5%；光滑连续件最后一次加密的误差比约为 4（二阶）。`permit_batch_24` 使用 2 线程、`1e-5` 残差口径完成 24×64 段核对；本机 Python `resource.getrusage` 测得墙钟约 16.4 s、子进程峰值 RSS 约 109 MiB，满足 18 s 与 192 MiB 上限。ASan 构建的 24 配置批处理也以退出码 0 完成且无 ASan/UBSan 诊断；ASan 的额外影子内存不计入该 Release 产品指标。ASan 构建可使用：

```sh
cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer -g -O1' \
  -DCMAKE_EXE_LINKER_FLAGS='-fsanitize=address,undefined'
cmake --build build-asan -j2
./build-asan/permit_tests
bash tests/ledger_flow.sh "$PWD/build-asan/permit_tool" "$PWD/data"
```

