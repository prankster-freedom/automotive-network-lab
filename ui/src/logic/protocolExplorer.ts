export type BoundaryId = 'T0-T1' | 'T1-T2' | 'T2-T3' | 'T3-T4' | 'T4-T5';

export interface ProtocolWireSegment {
  label: string;
  bytes: number;
  kind: 'transport' | 'protocol' | 'security' | 'payload';
  detail: string;
}

export interface ProtocolFlowStep {
  id: string;
  fromIdx: number;
  toIdx: number;
  label: string;
  boundary: BoundaryId;
  latencyHintUs: number;
  status: 'normal' | 'warning' | 'error';
  packetTag: string;
  explanation: string;
}

export interface ProtocolScenarioMode {
  id: string;
  label: string;
  badge: string;
  summary: string;
  steps: ProtocolFlowStep[];
}

export interface ProtocolGuideSpec {
  id: 'grpc_vss' | 'vhal' | 'someip_avtp' | 'can_uds_doip' | 'dds_zenoh' | 'secoc_pqc';
  title: string;
  shortTitle: string;
  featured: boolean;
  standard: string;
  actors: string[];
  wireSegments: ProtocolWireSegment[];
  modes: ProtocolScenarioMode[];
}

export const PROTOCOL_GUIDES: readonly ProtocolGuideSpec[] = [
  {
    id: 'grpc_vss',
    title: 'COVESA VSS / gRPC Databroker',
    shortTitle: 'gRPC VSS',
    featured: true,
    standard: 'gRPC 1.86.1 (HTTP/2) + Protobuf 7.37.1',
    actors: ['VSS Client Stub', 'HTTP/2 Channel', 'Databroker Service', 'Signal Store'],
    wireSegments: [
      { label: 'IP/TCP', bytes: 40, kind: 'transport', detail: '単一 TCP 接続上の HTTP/2 多重化' },
      { label: 'HTTP/2 Frame', bytes: 9, kind: 'protocol', detail: 'Length 24b + Type + Flags + StreamID 31b' },
      { label: 'gRPC Prefix', bytes: 5, kind: 'protocol', detail: 'Compressed 1B + Message-Length 4B' },
      { label: 'Protobuf Payload', bytes: 128, kind: 'payload', detail: 'VssSignalValue (path + timestamp + value)' },
    ],
    modes: [
      {
        id: 'server_stream',
        label: 'Server-Stream (SubscribeSignals)',
        badge: '高頻度テレメトリ',
        summary: 'ストリーム確立後は HPACK 圧縮と 5B gRPC Prefix のみで連続信号を高効率配信します。',
        steps: [
          {
            id: 'grpc-s1',
            fromIdx: 0,
            toIdx: 1,
            label: 'SubscribeSignals (HEADERS + grpc-timeout)',
            boundary: 'T0-T1',
            latencyHintUs: 45,
            status: 'normal',
            packetTag: 'H2 HEADERS',
            explanation: 'クライアントが VSS パス購読要求とデッドラインを HTTP/2 ストリームへ送出。',
          },
          {
            id: 'grpc-s2',
            fromIdx: 1,
            toIdx: 2,
            label: 'HTTP/2 デコード・購読登録',
            boundary: 'T1-T2',
            latencyHintUs: 32,
            status: 'normal',
            packetTag: 'STREAM OPEN',
            explanation: 'Databroker が HPACK ヘッダを復号し、購読リストへストリームを登録。',
          },
          {
            id: 'grpc-s3',
            fromIdx: 3,
            toIdx: 2,
            label: 'Vehicle.Speed 更新イベント取得',
            boundary: 'T2-T3',
            latencyHintUs: 18,
            status: 'normal',
            packetTag: 'VSS EVENT',
            explanation: '車両信号ストア更新を検知し、VssSignalValue を Protobuf エンコード。',
          },
          {
            id: 'grpc-s4',
            fromIdx: 2,
            toIdx: 1,
            label: 'DATA Frame (9B H2 + 5B Prefix + Protobuf)',
            boundary: 'T3-T4',
            latencyHintUs: 40,
            status: 'normal',
            packetTag: 'H2 DATA',
            explanation: 'ストリーム再確立なしで連続 DATA フレームを送出（Unary より低オーバーヘッド）。',
          },
          {
            id: 'grpc-s5',
            fromIdx: 1,
            toIdx: 0,
            label: 'OnRead コールバック到達',
            boundary: 'T4-T5',
            latencyHintUs: 25,
            status: 'normal',
            packetTag: 'APP RX',
            explanation: 'クライアント完了キューが起床し、アプリ層で最新車速値を受領。',
          },
        ],
      },
      {
        id: 'deadline_exceeded',
        label: '異常系: DEADLINE_EXCEEDED',
        badge: '異常系',
        summary: 'サーバー側遅延注入により grpc-timeout を超過し、クライアントが CANCELLED / DEADLINE_EXCEEDED を検知します。',
        steps: [
          {
            id: 'grpc-e1',
            fromIdx: 0,
            toIdx: 1,
            label: 'PublishValue (grpc-timeout: 5ms)',
            boundary: 'T0-T1',
            latencyHintUs: 40,
            status: 'normal',
            packetTag: 'RPC REQ',
            explanation: '厳格なデッドライン（例: 5 ms）を設定して Unary RPC を送出。',
          },
          {
            id: 'grpc-e2',
            fromIdx: 1,
            toIdx: 2,
            label: 'サーバー処理遅延・キュー滞留',
            boundary: 'T2-T3',
            latencyHintUs: 6200,
            status: 'warning',
            packetTag: 'STALL 6.2ms',
            explanation: '過負荷や障害注入によりサーバー応答がデッドラインを超過。',
          },
          {
            id: 'grpc-e3',
            fromIdx: 1,
            toIdx: 0,
            label: 'RST_STREAM -> DEADLINE_EXCEEDED',
            boundary: 'T4-T5',
            latencyHintUs: 5000,
            status: 'error',
            packetTag: 'STATUS=4',
            explanation: 'クライアントがタイムアウトを検知してストリームを中断し、デッドライン逸脱統計へ記録。',
          },
        ],
      },
    ],
  },
  {
    id: 'vhal',
    title: 'AAOS Vehicle HAL (Remote VHAL / AIDL)',
    shortTitle: 'AAOS vHAL',
    featured: true,
    standard: 'AOSP Virtualized AAOS (Trout) + CarPropertyManager',
    actors: ['CAN-FD Bus', 'VhalPropertyEngine', 'Remote VHAL gRPC', 'AAOS CarService'],
    wireSegments: [
      { label: 'gRPC / VirtIO', bytes: 54, kind: 'transport', detail: 'ホスト⇔ゲスト間 HTTP/2 (実車: AF_VSOCK)' },
      { label: 'VHAL Prop Header', bytes: 24, kind: 'protocol', detail: 'prop_id(4B) + area_id(4B) + timestamp(8B) + status(4B) + flags(4B)' },
      { label: 'Payload / SHM Desc', bytes: 64, kind: 'payload', detail: '<4096B は Inline Parcel / >=4096B は LargeParcelable SHM 切替' },
    ],
    modes: [
      {
        id: 'vur_rate',
        label: '1〜100Hz クランプ + VUR 間引き',
        badge: 'Stage B 制御',
        summary: '高頻度 CAN-FD 信号を 1〜100 Hz へクランプし、値不変サンプルを VUR で間引いて Binder/GC 負荷を抑えます。',
        steps: [
          {
            id: 'vhal-s1',
            fromIdx: 0,
            toIdx: 1,
            label: 'CAN-FD 0x11600207 (PERF_VEHICLE_SPEED 200Hz)',
            boundary: 'T0-T1',
            latencyHintUs: 120,
            status: 'normal',
            packetTag: 'CAN-FD',
            explanation: '車両バスから 5 ms 周期（200 Hz）で車速フレームが VHAL ホストへ着信。',
          },
          {
            id: 'vhal-s2',
            fromIdx: 1,
            toIdx: 1,
            label: 'Rate Clamp (100Hz) & VUR 重複判定',
            boundary: 'T2-T3',
            latencyHintUs: 15,
            status: 'warning',
            packetTag: 'VUR FILTER',
            explanation: '10 ms 未満の連投や前回と同値のサンプルを抑制（Stage B 二重適用は自動抑止）。',
          },
          {
            id: 'vhal-s3',
            fromIdx: 1,
            toIdx: 2,
            label: 'StartPropertyValuesStream 送信 (Remote VHAL)',
            boundary: 'T3-T4',
            latencyHintUs: 185,
            status: 'normal',
            packetTag: 'gRPC STREAM',
            explanation: '変化ありサンプルのみを RemoteVehicleHalService 経由で AAOS ゲストへ転送。',
          },
          {
            id: 'vhal-s4',
            fromIdx: 2,
            toIdx: 3,
            label: 'Binder 2-Hop + ART GC スケジューラ通過',
            boundary: 'T4-T5',
            latencyHintUs: 1450,
            status: 'warning',
            packetTag: 'BINDER+GC',
            explanation: 'CarService 経由でアプリへ配送。ART STW GC 発生時は p99 テールスパイクが顕在化。',
          },
        ],
      },
      {
        id: 'large_parcelable',
        label: 'LargeParcelable (>= 4,096 B SHM 切替)',
        badge: '大容量 IPC',
        summary: '4,096 B 以上のクラスタナビ状態は通常 Binder インライン転送から共有メモリ（SHM FD）経路へ切り替わります。',
        steps: [
          {
            id: 'vhal-l1',
            fromIdx: 0,
            toIdx: 1,
            label: 'kClusterNavigationState (8,192 B BYTES)',
            boundary: 'T0-T1',
            latencyHintUs: 210,
            status: 'normal',
            packetTag: '8KB PROP',
            explanation: '大容量ナビゲーション状態プロパティ（0x11700803）が更新。',
          },
          {
            id: 'vhal-l2',
            fromIdx: 1,
            toIdx: 2,
            label: '閾値判定 (>= 4096 B) -> SHM フラグ付与',
            boundary: 'T3-T4',
            latencyHintUs: 420,
            status: 'warning',
            packetTag: 'SHM FD',
            explanation: 'インラインコピーを避け共有メモリ確保・マッピング切替（setup overhead 発生）。',
          },
          {
            id: 'vhal-l3',
            fromIdx: 2,
            toIdx: 3,
            label: 'CarPropertyManager 受領・ゼロコピー参照',
            boundary: 'T4-T5',
            latencyHintUs: 160,
            status: 'normal',
            packetTag: 'ZERO-COPY',
            explanation: 'large_parcelable_count が加算され、大容量データでも Binder トランザクション上限を回避。',
          },
        ],
      },
    ],
  },
  {
    id: 'someip_avtp',
    title: 'SOME/IP (vsomeip 3.8) + AVTP IEEE 1722',
    shortTitle: 'SOME/IP + AVTP',
    featured: true,
    standard: 'AUTOSAR SOME/IP-SD/TP + IEEE Std 1722-2025',
    actors: ['ZCU / Client', 'vsomeip / Open1722', 'Eth Loopback', 'Central HPC Service'],
    wireSegments: [
      { label: 'IP/UDP', bytes: 28, kind: 'transport', detail: 'UDP 30509（TCP 時は 40 B）' },
      { label: 'SOME/IP Header', bytes: 16, kind: 'protocol', detail: 'ServiceID/MethodID/Length/ReqID/MsgType=0x20' },
      { label: 'TP Header', bytes: 4, kind: 'protocol', detail: 'Offset 28b (16B 単位) | Res 3b | More 1b' },
      { label: 'TP Segment', bytes: 1392, kind: 'payload', detail: 'UDP MTU 内に収まる 16B 整列セグメント' },
    ],
    modes: [
      {
        id: 'udp_tp',
        label: 'SOME/IP-SD + UDP/TP (4,096 B 分割)',
        badge: 'HoL 回避',
        summary: '4,096 B ペイロードを 1,392 B 単位の 3 セグメントへ分割送出し、TCP HoL ブロッキングを回避します。',
        steps: [
          {
            id: 'sip-s1',
            fromIdx: 3,
            toIdx: 1,
            label: 'SOME/IP-SD OfferService (0x4545:0x0421)',
            boundary: 'T0-T1',
            latencyHintUs: 60,
            status: 'normal',
            packetTag: 'SD OFFER',
            explanation: 'サービス発見（SD）でエンドポイントとイベントグループ購読を確立。',
          },
          {
            id: 'sip-s2',
            fromIdx: 0,
            toIdx: 1,
            label: 'REQUEST 4,096 B -> TP 3 分割 (1392+1392+1312 B)',
            boundary: 'T0-T1',
            latencyHintUs: 85,
            status: 'normal',
            packetTag: 'TP x3 SEG',
            explanation: 'max-payload-size-unreliable に従い MsgType=0x20 + 4B TP ヘッダで分割。',
          },
          {
            id: 'sip-s3',
            fromIdx: 1,
            toIdx: 2,
            label: 'UDP ループバック送出（Seg#0..#2）',
            boundary: 'T1-T2',
            latencyHintUs: 95,
            status: 'normal',
            packetTag: 'UDP 30509',
            explanation: '各セグメントが独立 UDP データグラムとして転送（他 RPC をブロックしない）。',
          },
          {
            id: 'sip-s4',
            fromIdx: 2,
            toIdx: 3,
            label: 'tp_reassembler 再構成完了・Service 実行',
            boundary: 'T2-T3',
            latencyHintUs: 110,
            status: 'normal',
            packetTag: 'REASSEMBLE',
            explanation: 'More=0 セグメント到着で元ペイロードを復元し、Service ハンドラを起動。',
          },
          {
            id: 'sip-s5',
            fromIdx: 3,
            toIdx: 0,
            label: 'RESPONSE TP 返送 -> on_message 到達',
            boundary: 'T4-T5',
            latencyHintUs: 130,
            status: 'normal',
            packetTag: 'RESP OK',
            explanation: '応答も同様に TP 分割・再構成されクライアントへ通知（Windows select 制約注記対象）。',
          },
        ],
      },
      {
        id: 'tcp_hol',
        label: 'TCP Reliable (ロス時 HoL 比較)',
        badge: '比較対照',
        summary: 'TCP 構成ではパケットロス発生時に再送完了まで同一接続の後続メッセージ全体が滞留（HoL）します。',
        steps: [
          {
            id: 'sip-t1',
            fromIdx: 0,
            toIdx: 2,
            label: 'TCP Stream REQUEST (16B Header + 4,096 B)',
            boundary: 'T0-T1',
            latencyHintUs: 90,
            status: 'normal',
            packetTag: 'TCP PUSH',
            explanation: 'TP 分割せず TCP ストリームへ連続書込。',
          },
          {
            id: 'sip-t2',
            fromIdx: 2,
            toIdx: 2,
            label: 'パケットロス発生 -> TCP 再送待機 (HoL)',
            boundary: 'T1-T2',
            latencyHintUs: 2400,
            status: 'error',
            packetTag: 'TCP RETX',
            explanation: '順序保証のため欠損セグメント再送完了まで後続 RPC も受信キューで停止。',
          },
          {
            id: 'sip-t3',
            fromIdx: 2,
            toIdx: 3,
            label: '再送完了後に一括解放・テールスパイク記録',
            boundary: 'T4-T5',
            latencyHintUs: 2650,
            status: 'warning',
            packetTag: 'p99 SPIKE',
            explanation: 'バースト的な後続到達により p99 / max 遅延が大きく悪化。',
          },
        ],
      },
    ],
  },
  {
    id: 'can_uds_doip',
    title: 'CAN FD/XL・DoIP・ISO-TP / UDS',
    shortTitle: 'CAN / DoIP',
    featured: false,
    standard: 'ISO 11898 / ISO 13400-2:2025 / ISO 14229-1',
    actors: ['Diag Tester', 'DoIP Edge GW', 'VirtualCanBroker', 'Target ECU'],
    wireSegments: [
      { label: 'DoIP Header', bytes: 8, kind: 'protocol', detail: 'Ver(1B) + Inv(1B) + PayloadType(2B) + Len(4B)' },
      { label: 'DoIP SA/TA', bytes: 4, kind: 'protocol', detail: 'Source(0x0E80) / Target(0x0100)' },
      { label: 'UDS PDU', bytes: 64, kind: 'payload', detail: '0x22 ReadDataByIdentifier / 0x27 SecurityAccess' },
    ],
    modes: [
      {
        id: 'doip_uds',
        label: 'DoIP -> DoCAN / UDS (0x22 F190)',
        badge: '標準診断',
        summary: '外部テスターの DoIP 診断要求を ZCU GW で ISO-TP/DoCAN へ変換し、ID 昇順調停で ECU へ配送します。',
        steps: [
          {
            id: 'can-s1',
            fromIdx: 0,
            toIdx: 1,
            label: 'DoIP 0x8001 Diagnostic Message (0x22 F190)',
            boundary: 'T0-T1',
            latencyHintUs: 75,
            status: 'normal',
            packetTag: 'DoIP TCP',
            explanation: 'Routing Activation 済み TCP セッションから UDS 要求を送信。',
          },
          {
            id: 'can-s2',
            fromIdx: 1,
            toIdx: 2,
            label: 'ISO-TP SF/FF/CF (0x7E0) -> CAN ID 昇順調停',
            boundary: 'T2-T3',
            latencyHintUs: 310,
            status: 'normal',
            packetTag: 'CAN ID 0x7E0',
            explanation: 'VirtualCanBroker が高優先制御 ID と調停し、理論バス占有時間を算出。',
          },
          {
            id: 'can-s3',
            fromIdx: 3,
            toIdx: 0,
            label: 'UDS 0x62 F190 VIN 応答 -> DoIP 返送',
            boundary: 'T4-T5',
            latencyHintUs: 420,
            status: 'normal',
            packetTag: 'UDS 0x62',
            explanation: 'ECU 応答が ISO-TP 再構成され、DoIP 0x8001 でテスターへ到達。',
          },
        ],
      },
    ],
  },
  {
    id: 'secoc_pqc',
    title: 'SecOC + TLS 1.3 ハイブリッド PQC + HTTP/3',
    shortTitle: 'SecOC / PQC',
    featured: false,
    standard: 'OpenSSL 3.5 LTS (ML-KEM / ML-DSA) + ngtcp2',
    actors: ['OTA Cloud', 'TCU (QUIC/PQC)', 'SecOC GW', 'Target ECU'],
    wireSegments: [
      { label: 'QUIC/H3', bytes: 48, kind: 'transport', detail: 'UDP + QUIC Short Header + HTTP/3 Frame' },
      { label: 'ML-DSA-44 Sig', bytes: 2420, kind: 'security', detail: 'FIPS 204 耐量子署名（ECDSA P-256 の約 38 倍）' },
      { label: 'SecOC Trailer', bytes: 5, kind: 'security', detail: 'Truncated FV (2B) + AES-128-CMAC (3B)' },
      { label: 'Payload', bytes: 256, kind: 'payload', detail: 'SOVD / OTA コマンド本体' },
    ],
    modes: [
      {
        id: 'hybrid_pqc',
        label: 'X25519MLKEM768 + ML-DSA-44',
        badge: '耐量子暗号',
        summary: 'ハイブリッド PQC 鍵交換と 2,420 B ML-DSA-44 署名がハンドシェイクおよび下流 DoCAN 分割に与える影響を可視化します。',
        steps: [
          {
            id: 'pqc-s1',
            fromIdx: 0,
            toIdx: 1,
            label: 'QUIC Initial + TLS 1.3 (X25519MLKEM768)',
            boundary: 'T0-T1',
            latencyHintUs: 680,
            status: 'normal',
            packetTag: 'PQC KEM',
            explanation: 'ML-KEM-768 鍵共有を含む ClientHello が複数 UDP パケットで到達。',
          },
          {
            id: 'pqc-s2',
            fromIdx: 1,
            toIdx: 2,
            label: 'ML-DSA-44 (2,420 B) 署名検証 + SecOC CMAC 付与',
            boundary: 'T2-T3',
            latencyHintUs: 920,
            status: 'warning',
            packetTag: 'ML-DSA 2.4KB',
            explanation: 'OpenSSL 3.5 で耐量子署名を検証し、車内 CAN 向けに SecOC 5B トレーラを付与。',
          },
          {
            id: 'pqc-s3',
            fromIdx: 2,
            toIdx: 3,
            label: 'SecOC Secured I-PDU -> ECU 検証完了',
            boundary: 'T4-T5',
            latencyHintUs: 340,
            status: 'normal',
            packetTag: 'SecOC OK',
            explanation: 'Freshness Value と 24-bit CMAC が一致し、ECU 処理が完了。',
          },
        ],
      },
    ],
  },
];

export function findProtocolGuide(id: string): ProtocolGuideSpec {
  return PROTOCOL_GUIDES.find((g) => g.id === id) ?? PROTOCOL_GUIDES[0];
}

export function suggestProtocolGuideForScenario(scenarioId: string): ProtocolGuideSpec['id'] {
  if (scenarioId.includes('vhal')) return 'vhal';
  if (scenarioId.includes('grpc')) return 'grpc_vss';
  if (scenarioId.includes('someip') || scenarioId.includes('1722')) return 'someip_avtp';
  if (scenarioId.includes('pqc') || scenarioId.includes('secoc')) return 'secoc_pqc';
  if (scenarioId.includes('doip') || scenarioId.includes('can')) return 'can_uds_doip';
  return 'grpc_vss';
}

export function computeWireOverheadPct(segments: readonly ProtocolWireSegment[]): number {
  const total = segments.reduce((acc, s) => acc + Math.max(0, s.bytes), 0);
  if (total <= 0) return 0;
  const payload = segments
    .filter((s) => s.kind === 'payload')
    .reduce((acc, s) => acc + Math.max(0, s.bytes), 0);
  return Math.max(0, Math.min(100, ((total - payload) / total) * 100));
}
