-- サンプル: 付けた GameObject を回し続ける
-- Inspector の Add Component から "Rotator" を付け、エディタ上端の "Run Scripts" を ON にすると回る
-- ログに出す文字列は ASCII にする（エディタの ImGui は日本語のフォントを読み込んでいないため）
local Rotator = Script.Component()

-- Inspector に出るプロパティ。宣言した順に並ぶ
Rotator:Property("speed", Type.Number, { default = 90.0, min = 0.0, max = 720.0, tooltip = "degrees per second" })
Rotator:Property("axis", Type.Vector3, { default = Vector3.new(0, 1, 0) })
Rotator:Property("spinning", Type.Boolean, { default = true })
Rotator:Property("label", Type.String, { default = "rotator", tooltip = "used in log messages" })
Rotator:Property("logInterval", Type.Integer, { default = 0, min = 0, max = 10, tooltip = "seconds between log messages (0 = off)" })
Rotator:Property("partner", Type.GameObject, { tooltip = "if set, this object also spins" })
Rotator:Property("text", Type.String, { default = "test text", tooltip = "additional text for log messages" })

function Rotator:Awake()
    -- Property に無いフィールドも自由に持てる（Inspector には出ない）
    self.elapsed = 0
    self.nextLog = 0
    Log.Info("Rotator:Awake on", self.gameObject.name)
end

function Rotator:Start()
    Log.Info("Rotator:Start on", self.gameObject.name, "label:", self.label)
end

local function spin(transform, delta)
    transform.rotation = transform.rotation - delta
end

function Rotator:Update(dt)
    if not self.spinning then return end
    local transform = self.transform
    if not transform then return end

    self.elapsed = self.elapsed + dt
    -- Transform の rotation はラジアン
    local delta = self.axis * (math.rad(self.speed) * dt)
    spin(transform, delta)

    -- partner（Inspector で選んだ GameObject）も一緒に回す。消されていたら何もしない
    if self.partner and self.partner:IsValid() then
        local partnerTransform = self.partner:GetComponent("Transform")
        if partnerTransform then
            spin(partnerTransform, delta)
        end
    end

    if self.logInterval > 0 and self.elapsed >= self.nextLog then
        self.nextLog = self.elapsed + self.logInterval
        Log.Info(self.label, "elapsed", self.elapsed)
    end

    if self.elapsed > 5 then
        Scene.Load("Main")
        Log.Info("Main Loaded")
    end

    -- Space を押すと止まる（Game View にフォーカスがあるときだけ入力が届く）
    if Input.GetKeyDown("Space") then
        self.spinning = false
        Log.Info(self.label, "stopped after", self.elapsed, "seconds")
    end
end

function Rotator:OnDestroy()
    Log.Info("Rotator:OnDestroy")
end

return Rotator
