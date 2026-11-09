-- サンプル: 付けた GameObject を回し続ける
-- Inspector の Add Component から "Rotator" を付け、Game View の "Run Scripts" を ON にすると回る
-- ログに出す文字列は ASCII にする（エディタの ImGui は日本語のフォントを読み込んでいないため）
local Rotator = Script.Component()

-- Inspector に出るプロパティ（Inspector での表示は Phase 3）。宣言した順に並ぶ
Rotator:Property("speed", Type.Number, { default = 90.0, min = 0.0, max = 720.0, tooltip = "degrees per second" })
Rotator:Property("axis", Type.Vector3, { default = Vector3.new(0, 1, 0) })
Rotator:Property("spinning", Type.Boolean, { default = true })

function Rotator:Awake()
    -- Property に無いフィールドも自由に持てる（Inspector には出ない）
    self.elapsed = 0
    Log.Info("Rotator:Awake on", self.gameObject.name)
end

function Rotator:Start()
    Log.Info("Rotator:Start on", self.gameObject.name)
end

function Rotator:Update(dt)
    if not self.spinning then return end
    local transform = self.transform
    if not transform then return end

    self.elapsed = self.elapsed + dt
    -- Transform の rotation はラジアン
    transform.rotation = transform.rotation + self.axis * (math.rad(self.speed) * dt)

    -- Space を押すと止まる（Game View にフォーカスがあるときだけ入力が届く）
    if Input.GetKeyDown("Space") then
        self.spinning = false
        Log.Info("Rotator stopped after", self.elapsed, "seconds")
    end
end

function Rotator:OnDestroy()
    Log.Info("Rotator:OnDestroy")
end

return Rotator
