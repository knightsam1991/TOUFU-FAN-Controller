// SPDX-License-Identifier: MIT
using FanControl.Plugins;

namespace FanControl.TouFuFanPlugin
{
    public class ControlSensor : IPluginControlSensor, IPluginControlSensor2
    {
        private readonly string _sn;
        private readonly int _index;
        private readonly object _sync = new object();
        private float? _value;
        private float _pendingValue;
        private bool _hasPending;
        private bool _claimed;

        public ControlSensor(string sn, int index)
        {
            _sn = sn;
            _index = index;
        }

        public string Id { get { return _sn + "/Control/" + _index; } }

        // 显示名必须与 FanSensor 区分开：同一个物理风扇同时注册了一个只读 Sensor
        // 和一个可写 Control，若两者都叫 "Fan #n"，FanControl 的 Controls 卡片与
        // Sensors 列表里会出现 20 个完全同名的项，选传感器绑定时无法分辨。
        // 只改显示名，Id 与 PairedFanSensorId 保持原样，已有配置不会失效。
        public string Name { get { return "[" + ShortSn() + "] Control #" + (_index + 1); } }

        public string PairedFanSensorId { get { return _sn + "/Fan/" + _index; } }

        public float? Value { get { lock (_sync) { return _value; } } }
        public bool HasPendingChange { get { lock (_sync) { return _hasPending; } } }
        public float PendingValue { get { lock (_sync) { return _pendingValue; } } }

        public bool Claimed { get { lock (_sync) { return _claimed; } } }

        public void Set(float val)
        {
            /* FanControl 控制线程调用，与插件 Update() 线程并发：整组字段原子更新 */
            lock (_sync)
            {
                _claimed = true;
                _value = val;
                _pendingValue = val;
                _hasPending = true;
            }
        }

        public void Reset()
        {
            lock (_sync)
            {
                _claimed = false;
                _hasPending = false;
                _value = null;
                _pendingValue = 0f;
            }
        }

        public void Update() { }

        /* 取一份待下发值（不清标志：发送成功后再按值清除，发送失败/期间有新 Set 都不丢） */
        public bool TryGetPending(out float val)
        {
            lock (_sync)
            {
                val = _pendingValue;
                return _hasPending;
            }
        }

        public void ClearPending(float sentValue)
        {
            lock (_sync)
            {
                if (_hasPending && _pendingValue == sentValue) _hasPending = false;
            }
        }

        public void ClearPending()
        {
            lock (_sync) { _hasPending = false; }
        }

        /* 重新接管时把当前缓存值标为待下发：固件可能已退回本地曲线，
         * 重连或检测到接管状态丢失后需要把占空比补发一遍 */
        public void MarkPending()
        {
            lock (_sync)
            {
                if (!_claimed || !_value.HasValue) return;
                _pendingValue = _value.Value;
                _hasPending = true;
            }
        }

        private string ShortSn()
        {
            if (string.IsNullOrEmpty(_sn)) return "TFC-????";
            string s = _sn;
            if (s.Length > 4) s = s.Substring(s.Length - 4);
            return "TFC-" + s.ToUpperInvariant();
        }
    }
}
