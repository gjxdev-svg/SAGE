// Put this file in Editor/Scene/VisualScript/ScriptGraph.cpp
#include "Scene/VisualScript/ScriptGraph.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <set>

namespace Sage {

    using nlohmann::json;

    // ============================================================================================================
    //  Node library
    // ============================================================================================================
    namespace {

        // C# method names of the script events (they match Script.cs in SageScriptCore).
        constexpr const char* kMethodStart = "Start";
        constexpr const char* kMethodUpdate = "Update";
        constexpr const char* kMethodFixedUpdate = "FixedUpdate";
        constexpr const char* kMethodDraw = "Draw";
        constexpr const char* kMethodEnd = "End";

        PinDesc In(const char* name, PinType type, json def, const char* suggest = "") {
            PinDesc p;
            p.name = name;
            p.type = type;
            p.defaultValue = std::move(def);
            p.suggest = suggest;
            return p;
        }

        PinDesc Out(PinType type) {
            PinDesc p;
            p.name = "value";
            p.type = type;
            return p;
        }

        NodeDesc EventNode(const char* type, const char* title, const char* subtitle, const char* method, const char* doc) {
            NodeDesc d;
            d.type = type; d.title = title; d.category = "Events"; d.kind = NodeKind::Event;
            d.subtitle = subtitle; d.doc = doc; d.flowOuts = { "then" }; d.emit = method;
            return d;
        }

        NodeDesc ActionNode(const char* type, const char* title, const char* category, const char* doc,
            std::vector<PinDesc> inputs, const char* emit) {
            NodeDesc d;
            d.type = type; d.title = title; d.category = category; d.kind = NodeKind::Action;
            d.doc = doc; d.flowIn = true; d.flowOuts = { "then" };
            d.inputs = std::move(inputs); d.emit = emit;
            return d;
        }

        NodeDesc ValueNode(const char* type, const char* title, const char* category, const char* doc,
            std::vector<PinDesc> inputs, PinType result, const char* emit) {
            NodeDesc d;
            d.type = type; d.title = title; d.category = category; d.kind = NodeKind::Value;
            d.doc = doc; d.inputs = std::move(inputs); d.outputs = { Out(result) }; d.emit = emit;
            return d;
        }

        std::vector<NodeDesc> BuildLibrary() {
            using T = PinType;
            std::vector<NodeDesc> v;

            // ---- Events (the methods the engine looks for on a Script) ----
            // The last column is the C# method the engine looks for. If the Script API renames them, change them HERE only.
            v.push_back(EventNode("Event.Start", "Start", "Once, when it starts", kMethodStart, "Runs once, when the script is created."));
            v.push_back(EventNode("Event.Update", "Update", "Every frame", kMethodUpdate, "Runs every frame. Check \"pressed\" input here."));
            v.push_back(EventNode("Event.FixedUpdate", "FixedUpdate", "60 times a second", kMethodFixedUpdate, "Runs at a fixed 60 Hz, right after the physics step."));
            v.push_back(EventNode("Event.Draw", "Draw", "Screen pass", kMethodDraw, "Runs in the screen pass: DrawText works only here."));
            v.push_back(EventNode("Event.End", "End", "When it is removed", kMethodEnd, "Runs when the script is removed."));

            // ---- Logic ----
            {
                NodeDesc d;
                d.type = "Flow.If"; d.title = "If"; d.category = "Logic"; d.kind = NodeKind::Flow;
                d.doc = "Runs True when the condition is true, otherwise False.";
                d.flowIn = true; d.flowOuts = { "True", "False" };
                d.inputs = { In("Condition", T::Bool, false) };
                v.push_back(std::move(d));
            }
            {
                NodeDesc d;
                d.type = "Flow.For"; d.title = "For"; d.category = "Logic"; d.kind = NodeKind::Flow;
                d.doc = "Repeats the Body for every whole number from start up to (not including) end. The counter is a variable with the name you give it.";
                d.flowIn = true; d.flowOuts = { "Body" };
                PinDesc counter = In("counter", T::String, "i");
                counter.rawText = true;
                d.inputs = { counter, In("start", T::Int, 0), In("end", T::Int, 10) };
                v.push_back(std::move(d));
            }
            {
                NodeDesc d;
                d.type = "Flow.While"; d.title = "While"; d.category = "Logic"; d.kind = NodeKind::Flow;
                d.doc = "Repeats the Body for as long as the condition is true. Make sure something in the Body can make it false.";
                d.flowIn = true; d.flowOuts = { "Body" };
                d.inputs = { In("Condition", T::Bool, false) };
                v.push_back(std::move(d));
            }
            v.push_back(ValueNode("Logic.And", "And", "Logic", "True when both inputs are true.",
                { In("a", T::Bool, false), In("b", T::Bool, false) }, T::Bool, "({a} && {b})"));
            v.push_back(ValueNode("Logic.Or", "Or", "Logic", "True when at least one input is true.",
                { In("a", T::Bool, false), In("b", T::Bool, false) }, T::Bool, "({a} || {b})"));
            v.push_back(ValueNode("Logic.Not", "Not", "Logic", "Turns true into false and false into true.",
                { In("a", T::Bool, false) }, T::Bool, "(!{a})"));
            v.push_back(ValueNode("Logic.Greater", "Greater", "Logic", "True when a is bigger than b.",
                { In("a", T::Float, 0.0), In("b", T::Float, 0.0) }, T::Bool, "({a} > {b})"));
            v.push_back(ValueNode("Logic.Less", "Less", "Logic", "True when a is smaller than b.",
                { In("a", T::Float, 0.0), In("b", T::Float, 0.0) }, T::Bool, "({a} < {b})"));
            v.push_back(ValueNode("Logic.Equal", "Equal", "Logic", "True when a and b are the same number.",
                { In("a", T::Float, 0.0), In("b", T::Float, 0.0) }, T::Bool, "({a} == {b})"));

            // ---- Input ----
            v.push_back(ValueNode("Input.Pressed", "WasKeyPressed", "Input",
                "True only on the frame the input goes down. Takes a key, a mouse button or an action name.",
                { In("key", T::String, "Space", "inputs") }, T::Bool, "Pressed({key})"));
            v.push_back(ValueNode("Input.Held", "IsKeyHeld", "Input",
                "True while the input is down. Takes a key, a mouse button or an action name.",
                { In("key", T::String, "Space", "inputs") }, T::Bool, "Held({key})"));
            v.push_back(ValueNode("Input.Released", "WasKeyReleased", "Input",
                "True only on the frame the input comes up. Takes a key, a mouse button or an action name.",
                { In("key", T::String, "Space", "inputs") }, T::Bool, "Released({key})"));
            v.push_back(ValueNode("Input.Axis", "GetAxis", "Input",
                "A value from -1 to 1 for an Axis action such as \"Move\".",
                { In("action", T::String, "Move", "actions") }, T::Float, "Axis({action})"));
            v.push_back(ActionNode("Input.Rumble", "Rumble", "Input", "Shakes the gamepad. Strength goes from 0 to 1, time is in seconds.",
                { In("strength", T::Float, 0.5), In("seconds", T::Float, 0.2) }, "Rumble({strength}, {seconds})"));

            // ---- Movement ----
            v.push_back(ActionNode("Movement.Move", "Move", "Movement", "Shifts this object by an amount. For physics objects use velocity.",
                { In("x", T::Float, 0.0), In("y", T::Float, 0.0) }, "Move({x}, {y})"));
            v.push_back(ActionNode("Movement.SetPosition", "SetPosition", "Movement", "Places this object at a point. For physics objects use Teleport.",
                { In("x", T::Float, 0.0), In("y", T::Float, 0.0) }, "SetPosition({x}, {y})"));
            v.push_back(ActionNode("Movement.Rotate", "Rotate", "Movement", "Turns this object by an angle in radians.",
                { In("radians", T::Float, 0.0) }, "Rotate({radians})"));
            v.push_back(ActionNode("Movement.SetRotation", "SetRotation", "Movement", "Sets the rotation of this object, in radians.",
                { In("radians", T::Float, 0.0) }, "SetRotation({radians})"));
            v.push_back(ValueNode("Movement.PositionX", "PositionX", "Movement", "Where this object is, left to right.", {}, T::Float, "Position().X"));
            v.push_back(ValueNode("Movement.PositionY", "PositionY", "Movement", "Where this object is, bottom to top.", {}, T::Float, "Position().Y"));
            v.push_back(ValueNode("Movement.Rotation", "Rotation", "Movement", "Rotation of this object, in radians.", {}, T::Float, "Rotation()"));

            // ---- Physics ----
            v.push_back(ActionNode("Physics.AddVelocity", "AddVelocity", "Physics", "Pushes this object upward, which makes it jump.",
                { In("x", T::Float, 0.0), In("y", T::Float, 0.0) }, "AddVelocity({x}, {y})"));
            v.push_back(ActionNode("Physics.SetVelocity", "SetVelocity", "Physics", "Sets the speed and direction of this object.",
                { In("x", T::Float, 0.0), In("y", T::Float, 0.0) }, "SetVelocity({x}, {y})"));
            v.push_back(ActionNode("Physics.Teleport", "Teleport", "Physics", "Moves this object instantly and stops it. Use for respawns.",
                { In("x", T::Float, 0.0), In("y", T::Float, 0.0) }, "Teleport({x}, {y})"));
            v.push_back(ActionNode("Physics.SetGravity", "SetGravity", "Physics", "Sets gravity for the whole world. (0, -9.81) is normal gravity.",
                { In("x", T::Float, 0.0), In("y", T::Float, -9.81) }, "SetGravity({x}, {y})"));
            v.push_back(ValueNode("Physics.OnGround", "OnGround", "Physics", "True if this object is standing on something.", {}, T::Bool, "OnGround()"));
            v.push_back(ValueNode("Physics.VelocityX", "VelocityX", "Physics", "Speed of this object, left to right.", {}, T::Float, "Velocity().X"));
            v.push_back(ValueNode("Physics.VelocityY", "VelocityY", "Physics", "Speed of this object, up and down.", {}, T::Float, "Velocity().Y"));

            // ---- Sprites ----
            v.push_back(ActionNode("Sprites.Flip", "Flip", "Sprites", "Mirrors the sprite of this object horizontally.",
                { In("flipped", T::Bool, true) }, "Flip({flipped})"));
            v.push_back(ActionNode("Sprites.SetColor", "SetColor", "Sprites", "Tints this object. Each value goes from 0 to 1.",
                { In("r", T::Float, 1.0), In("g", T::Float, 1.0), In("b", T::Float, 1.0), In("a", T::Float, 1.0) }, "SetColor({r}, {g}, {b}, {a})"));
            v.push_back(ActionNode("Sprites.SetSize", "SetSize", "Sprites", "Sets the sprite width and height of this object.",
                { In("width", T::Float, 1.0), In("height", T::Float, 1.0) }, "SetSize({width}, {height})"));
            v.push_back(ActionNode("Sprites.SetLayer", "SetLayer", "Sprites", "Sets the draw layer of this object. Higher draws on top.",
                { In("layer", T::Int, 0) }, "SetLayer({layer})"));

            // ---- Camera ----
            v.push_back(ActionNode("Camera.SetCamera", "SetCamera", "Camera", "Jumps the camera to a point.",
                { In("x", T::Float, 0.0), In("y", T::Float, 0.0) }, "SetCamera({x}, {y})"));
            v.push_back(ActionNode("Camera.FollowCamera", "FollowCamera", "Camera", "Smoothly moves the camera toward a point. Use it every frame.",
                { In("x", T::Float, 0.0), In("y", T::Float, 0.0), In("speed", T::Float, 8.0) }, "FollowCamera({x}, {y}, {speed})"));
            v.push_back(ActionNode("Camera.SetCameraHeight", "SetCameraHeight", "Camera", "How many world units are visible from the bottom of the screen to the top.",
                { In("height", T::Float, 10.0) }, "SetCameraHeight({height})"));

            // ---- Math ----
            v.push_back(ValueNode("Math.Add", "Add", "Math", "a + b", { In("a", T::Float, 0.0), In("b", T::Float, 0.0) }, T::Float, "({a} + {b})"));
            v.push_back(ValueNode("Math.Subtract", "Subtract", "Math", "a - b", { In("a", T::Float, 0.0), In("b", T::Float, 0.0) }, T::Float, "({a} - {b})"));
            v.push_back(ValueNode("Math.Multiply", "Multiply", "Math", "a * b", { In("a", T::Float, 1.0), In("b", T::Float, 1.0) }, T::Float, "({a} * {b})"));
            v.push_back(ValueNode("Math.Divide", "Divide", "Math", "a / b", { In("a", T::Float, 1.0), In("b", T::Float, 1.0) }, T::Float, "({a:f} / {b:f})"));
            v.push_back(ValueNode("Math.Min", "Min", "Math", "The smaller of a and b.", { In("a", T::Float, 0.0), In("b", T::Float, 0.0) }, T::Float, "float.Min({a:f}, {b:f})"));
            v.push_back(ValueNode("Math.Max", "Max", "Math", "The bigger of a and b.", { In("a", T::Float, 0.0), In("b", T::Float, 0.0) }, T::Float, "float.Max({a:f}, {b:f})"));
            v.push_back(ValueNode("Math.Abs", "Abs", "Math", "The value without its sign.", { In("value", T::Float, 0.0) }, T::Float, "float.Abs({value:f})"));
            v.push_back(ValueNode("Math.Clamp", "Clamp", "Math", "Keeps the value between min and max.",
                { In("value", T::Float, 0.0), In("min", T::Float, 0.0), In("max", T::Float, 1.0) }, T::Float, "float.Clamp({value:f}, {min:f}, {max:f})"));
            v.push_back(ValueNode("Math.RandomNumber", "RandomNumber", "Math", "A random number from min up to (not including) max.",
                { In("min", T::Float, 0.0), In("max", T::Float, 1.0) }, T::Float, "RandomNumber({min}, {max})"));
            v.back().pure = false;   // a new answer every time it is asked: computed once per event run

            // ---- Time ----
            v.push_back(ValueNode("Time.DeltaTime", "DeltaTime", "Time", "Seconds covered by this Update or FixedUpdate. Multiply speeds by it.", {}, T::Float, "DeltaTime()"));
            v.push_back(ValueNode("Time.GameTime", "GameTime", "Time", "Seconds of gameplay since the scripts were loaded.", {}, T::Float, "GameTime()"));

            // ---- Debug ----
            v.push_back(ActionNode("Debug.Print", "Print", "Debug", "Writes a message to the Console. Plug in any value: text, a number, true/false.",
                { In("text", T::String, "Hello") }, "Print({text})"));
            v.back().inputs[0].acceptsAny = true;
            v.push_back(ActionNode("Debug.PrintWarning", "PrintWarning", "Debug", "Writes a yellow warning to the Console. Plug in any value.",
                { In("text", T::String, "Careful") }, "PrintWarning({text})"));
            v.back().inputs[0].acceptsAny = true;
            v.push_back(ActionNode("Debug.PrintError", "PrintError", "Debug", "Writes a red error to the Console. Plug in any value.",
                { In("text", T::String, "Something went wrong") }, "PrintError({text})"));
            v.back().inputs[0].acceptsAny = true;
            v.push_back(ActionNode("Debug.Log", "Log", "Debug", "Writes a message under your own category (the Console's Source column), for example \"combat\".",
                { In("category", T::String, "game"), In("text", T::String, "Hello") }, "Log({category}, {text})"));
            v.back().inputs[1].acceptsAny = true;
            v.push_back(ActionNode("Debug.LogWarning", "LogWarning", "Debug", "Like Log, but shown as a yellow warning.",
                { In("category", T::String, "game"), In("text", T::String, "Careful") }, "LogWarning({category}, {text})"));
            v.back().inputs[1].acceptsAny = true;
            v.push_back(ActionNode("Debug.LogError", "LogError", "Debug", "Like Log, but shown as a red error.",
                { In("category", T::String, "game"), In("text", T::String, "Something went wrong") }, "LogError({category}, {text})"));
            v.back().inputs[1].acceptsAny = true;
            {
                NodeDesc d = ActionNode("Debug.Throw", "Throw", "Debug", "Throws an exception: the script stops here for this frame and the Console shows the error with a stack trace.",
                    { In("exception", T::String, "new System.Exception(\"Something went wrong\")") }, "throw {exception}");
                d.inputs[0].rawText = true;
                d.inputs[0].acceptsAny = true;
                d.flowOuts.clear();   // nothing runs after a throw
                v.push_back(std::move(d));
            }

            // ---- Screen ----
            v.push_back(ActionNode("Screen.DrawText", "DrawText", "Screen", "Draws text on screen; (0, 0) is the bottom-left corner. Use it in Draw.",
                { In("text", T::String, "Text"), In("x", T::Float, 20.0), In("y", T::Float, 20.0), In("size", T::Float, 24.0) },
                "DrawText({text}, {x}, {y}, {size})"));

            // ---- Code: a line of your own C# in the middle of the flow ----
            {
                NodeDesc d = ActionNode("Code.Statement", "Code", "Code",
                    "Your own C# code. Edit it in the code editor; it is written to the script exactly as it is here.",
                    { In("code", T::String, "// your code") }, "{code}");
                v.push_back(std::move(d));
            }

            // ---- Variables inside an event: "string text = null;" ----
            {
                PinDesc type = In("type", T::String, "var");
                type.rawText = true;
                PinDesc name = In("name", T::String, "value");
                name.rawText = true;
                PinDesc value = In("value", T::String, "0");
                value.rawText = true;
                value.acceptsAny = true;
                NodeDesc d = ActionNode("Code.Declare", "Declare", "Code",
                    "Makes a variable that lives until the end of this event. Type can be var, int, float, bool, string ... Read it in other nodes by typing its name.",
                    { type, name, value }, "{type} {name} = {value}");
                v.push_back(std::move(d));
            }

            // ---- Objects ----
            v.push_back(ActionNode("Objects.Destroy", "Destroy", "Objects", "Removes this object.", {}, "Destroy()"));

            return v;
        }

        const std::vector<NodeDesc>& Library() {
            static const std::vector<NodeDesc> lib = BuildLibrary();
            return lib;
        }

        json TypeDefault(PinType t) {
            switch (t) {
            case PinType::Bool:   return false;
            case PinType::Int:    return 0;
            case PinType::String: return "";
            default:              return 0.0;
            }
        }

        bool ValueMatches(PinType t, const json& v) {
            if (IsExprValue(v)) return true;   // C# text written in the code: any pin takes it
            switch (t) {
            case PinType::Bool:   return v.is_boolean();
            case PinType::Int:
            case PinType::Float:  return v.is_number();
            case PinType::String: return v.is_string();
            default:              return false;
            }
        }

        const PinDesc* FindInput(const NodeDesc& d, const std::string& name) {
            for (const PinDesc& p : d.inputs) if (p.name == name) return &p;
            return nullptr;
        }

    } // namespace

    namespace {
        std::list<NodeDesc>& UserDescs() { static std::list<NodeDesc> list; return list; }

        bool SameDesc(const NodeDesc& a, const NodeDesc& b) {
            if (a.type != b.type || a.title != b.title || a.doc != b.doc || a.kind != b.kind || a.emit != b.emit || a.pure != b.pure) return false;
            if (a.inputs.size() != b.inputs.size() || a.outputs.size() != b.outputs.size()) return false;
            for (size_t i = 0; i < a.inputs.size(); ++i)
                if (a.inputs[i].name != b.inputs[i].name || a.inputs[i].type != b.inputs[i].type || a.inputs[i].defaultValue != b.inputs[i].defaultValue) return false;
            for (size_t i = 0; i < a.outputs.size(); ++i)
                if (a.outputs[i].name != b.outputs[i].name || a.outputs[i].type != b.outputs[i].type) return false;
            return true;
        }
    }

    const NodeDesc* FindNodeDesc(const std::string& type) {
        for (const NodeDesc& d : Library()) if (d.type == type) return &d;
        for (const NodeDesc& d : UserDescs()) if (d.type == type) return &d;
        return nullptr;
    }

    void SetUserNodeDescs(std::vector<NodeDesc> descs) {
        std::list<NodeDesc>& now = UserDescs();
        bool same = now.size() == descs.size();
        if (same) {
            size_t i = 0;
            for (const NodeDesc& d : now) if (!SameDesc(d, descs[i++])) { same = false; break; }
        }
        if (same) return;
        now.assign(descs.begin(), descs.end());
    }

    const std::list<NodeDesc>& UserNodeDescs() { return UserDescs(); }

    std::vector<const NodeDesc*> AllNodeDescPtrs() {
        std::vector<const NodeDesc*> all;
        for (const NodeDesc& d : Library()) all.push_back(&d);
        for (const NodeDesc& d : UserDescs()) all.push_back(&d);
        return all;
    }

    const std::vector<NodeDesc>& AllNodeDescs() { return Library(); }

    const std::vector<std::string>& NodeCategories() {
        static const std::vector<std::string> cats = {
            "Events", "Logic", "Input", "Movement", "Physics", "Sprites", "Camera", "Math", "Time", "Debug", "Screen", "Objects", "Code", "My Functions", "My Variables" };
        return cats;
    }

    std::string HashText(const std::string& text) {
        unsigned long long h = 1469598103934665603ULL;
        for (const char c : text) { h ^= static_cast<unsigned char>(c); h *= 1099511628211ULL; }
        char buf[24];
        std::snprintf(buf, sizeof(buf), "%016llx", h);
        return buf;
    }

    bool IsExprValue(const json& v) { return v.is_object() && v.contains("expr") && v["expr"].is_string(); }
    json MakeExprValue(const std::string& text) { return json{ { "expr", text } }; }

    const char* PinTypeName(PinType t) {
        switch (t) {
        case PinType::Flow:   return "Flow";
        case PinType::Bool:   return "Bool";
        case PinType::Float:  return "Float";
        case PinType::Int:    return "Int";
        case PinType::String: return "String";
        }
        return "?";
    }

    bool PinTypesCompatible(PinType from, PinType to) {
        if (from == to) return true;
        return from == PinType::Int && to == PinType::Float;
    }

    bool PinAccepts(PinType from, const PinDesc& pin) {
        if (pin.acceptsAny && from != PinType::Flow) return true;
        return PinTypesCompatible(from, pin.type);
    }

    std::string PinHelpText(PinType type, bool isOutput) {
        auto Article = [](PinType t) { return std::string(t == PinType::Int ? "an " : "a "); };
        if (type == PinType::Flow)
            return isOutput ? "Flow output. Plugs into the white arrow (flow input) of the node that should run next."
            : "Flow input. Takes the white arrow (flow output) of the node that runs before this one.";
        std::string accepted, goesTo;
        for (const PinType t : { PinType::Bool, PinType::Float, PinType::Int, PinType::String }) {
            if (PinTypesCompatible(t, type)) { if (!accepted.empty()) accepted += " or "; accepted += Article(t) + PinTypeName(t); }
            if (PinTypesCompatible(type, t)) { if (!goesTo.empty()) goesTo += " or "; goesTo += Article(t) + PinTypeName(t) + " input"; }
        }
        const std::string name = PinTypeName(type);
        return isOutput ? name + " output. Plugs into " + goesTo + "."
            : name + " input. Accepts " + accepted + (accepted.find(" or ") == std::string::npos ? " value." : " value.");
    }

    bool GeneratedCode::HasErrors() const {
        for (const Diagnostic& d : diagnostics)
            if (d.severity == Diagnostic::Severity::Error) return true;
        return false;
    }

    // ============================================================================================================
    //  Editing
    // ============================================================================================================
    int ScriptGraph::AddNode(const std::string& type, float x, float y) {
        if (!FindNodeDesc(type)) return 0;
        GraphNode n;
        n.id = m_nextId++;
        n.type = type;
        n.x = x;
        n.y = y;
        nodes.push_back(std::move(n));
        return nodes.back().id;
    }

    void ScriptGraph::RemoveNode(int id) {
        nodes.erase(std::remove_if(nodes.begin(), nodes.end(), [id](const GraphNode& n) { return n.id == id; }), nodes.end());
        links.erase(std::remove_if(links.begin(), links.end(), [id](const GraphLink& l) { return l.from == id || l.to == id; }), links.end());
    }

    GraphNode* ScriptGraph::Find(int id) {
        for (GraphNode& n : nodes) if (n.id == id) return &n;
        return nullptr;
    }

    const GraphNode* ScriptGraph::Find(int id) const {
        for (const GraphNode& n : nodes) if (n.id == id) return &n;
        return nullptr;
    }

    const GraphLink* ScriptGraph::LinkIntoInput(int node, const std::string& pin) const {
        for (const GraphLink& l : links) if (l.to == node && l.toPin == pin) return &l;
        return nullptr;
    }

    const GraphLink* ScriptGraph::LinkFromFlowOut(int node, const std::string& pin) const {
        for (const GraphLink& l : links) if (l.from == node && l.fromPin == pin) return &l;
        return nullptr;
    }

    std::vector<int> ScriptGraph::FlowTargets(int node, const std::string& pin) const {
        std::vector<int> ids;
        for (const GraphLink& l : links)
            if (l.from == node && l.fromPin == pin && l.toPin == kFlowInPin && Find(l.to)) ids.push_back(l.to);
        std::sort(ids.begin(), ids.end(), [this](int a, int b) {
            const GraphNode* na = Find(a);
            const GraphNode* nb = Find(b);
            if (na->y != nb->y) return na->y < nb->y;
            if (na->x != nb->x) return na->x < nb->x;
            return a < b;
            });
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        return ids;
    }

    bool ScriptGraph::HasLinkTouching(int node, const std::string& pin) const {
        for (const GraphLink& l : links)
            if ((l.from == node && l.fromPin == pin) || (l.to == node && l.toPin == pin)) return true;
        return false;
    }

    bool ScriptGraph::ReachesByData(int fromNode, int target) const {
        std::set<int> seen;
        std::vector<int> stack = { fromNode };
        while (!stack.empty()) {
            const int cur = stack.back();
            stack.pop_back();
            if (!seen.insert(cur).second) continue;
            for (const GraphLink& l : links) {
                if (l.to != cur || l.toPin == kFlowInPin) continue;   // data inputs only
                if (l.from == target) return true;
                stack.push_back(l.from);
            }
        }
        return false;
    }

    bool ScriptGraph::ReachesByFlow(int fromNode, int target) const {
        std::set<int> seen;
        std::vector<int> stack = { fromNode };
        while (!stack.empty()) {
            const int cur = stack.back();
            stack.pop_back();
            if (!seen.insert(cur).second) continue;
            if (cur == target) return true;
            for (const GraphLink& l : links) {
                if (l.from != cur || l.toPin != kFlowInPin) continue;
                stack.push_back(l.to);
            }
        }
        return false;
    }

    bool ScriptGraph::CanConnect(int from, const std::string& fromPin, int to, const std::string& toPin, std::string* why) const {
        auto fail = [&](const char* message) {
            if (why) *why = message;
            return false;
            };

        if (from == to) return fail("A node cannot connect to itself.");
        const GraphNode* a = Find(from);
        const GraphNode* b = Find(to);
        if (!a || !b) return fail("That node does not exist.");
        const NodeDesc* da = FindNodeDesc(a->type);
        const NodeDesc* db = FindNodeDesc(b->type);
        if (!da || !db) return fail("Unknown node type.");

        bool outFlow = false;
        PinType outType = PinType::Flow;
        if (std::find(da->flowOuts.begin(), da->flowOuts.end(), fromPin) != da->flowOuts.end()) {
            outFlow = true;
        }
        else {
            const auto it = std::find_if(da->outputs.begin(), da->outputs.end(), [&](const PinDesc& p) { return p.name == fromPin; });
            if (it == da->outputs.end()) return fail("That is not an output pin.");
            outType = it->type;
        }

        bool inFlow = false;
        PinType inType = PinType::Flow;
        bool inAny = false;
        if (toPin == kFlowInPin && db->flowIn) {
            inFlow = true;
        }
        else {
            const PinDesc* p = FindInput(*db, toPin);
            if (!p) return fail("That is not an input pin.");
            inType = p->type;
            inAny = p->acceptsAny;
        }

        if (outFlow != inFlow) return fail("Flow pins connect to flow pins, value pins to value pins.");
        if (!outFlow && !inAny && !PinTypesCompatible(outType, inType)) {
            if (why) *why = std::string(PinTypeName(outType)) + " cannot plug into a " + PinTypeName(inType) + " pin.";
            return false;
        }

        if (outFlow) {
            if (ReachesByFlow(to, from)) return fail("That would make the flow loop back on itself (loops are not supported yet).");
        }
        else {
            if (ReachesByData(from, to)) return fail("That would make a value depend on itself.");
        }
        return true;
    }

    bool ScriptGraph::Connect(int from, const std::string& fromPin, int to, const std::string& toPin, std::string* why) {
        if (!CanConnect(from, fromPin, to, toPin, why)) return false;

        const NodeDesc* db = FindNodeDesc(Find(to)->type);
        const bool dataIn = !(toPin == kFlowInPin && db->flowIn);

        // A value input has one source. A flow output can lead to several nodes (they run top to bottom).
        if (dataIn)
            links.erase(std::remove_if(links.begin(), links.end(), [&](const GraphLink& l) { return l.to == to && l.toPin == toPin; }), links.end());

        GraphLink link{ from, fromPin, to, toPin };
        if (std::find(links.begin(), links.end(), link) == links.end()) links.push_back(std::move(link));
        return true;
    }

    void ScriptGraph::RemoveLink(const GraphLink& link) {
        links.erase(std::remove(links.begin(), links.end(), link), links.end());
    }

    json ScriptGraph::GetValue(const GraphNode& node, const PinDesc& pin) const {
        const auto it = node.values.find(pin.name);
        if (it != node.values.end() && ValueMatches(pin.type, it->second)) return it->second;
        if (!pin.defaultValue.is_null() && ValueMatches(pin.type, pin.defaultValue)) return pin.defaultValue;
        return TypeDefault(pin.type);
    }

    void ScriptGraph::SetValue(int node, const std::string& pin, json value) {
        if (GraphNode* n = Find(node)) n->values[pin] = std::move(value);
    }

    // ============================================================================================================
    //  JSON
    // ============================================================================================================
    namespace {

        constexpr const char* kBlueprintFormat = "sage.blueprint";

        std::string GetString(const json& o, const char* key, const std::string& def) {
            const auto it = o.find(key);
            return (it != o.end() && it->is_string()) ? it->get<std::string>() : def;
        }

        double GetNumber(const json& o, const char* key, double def) {
            const auto it = o.find(key);
            return (it != o.end() && it->is_number()) ? it->get<double>() : def;
        }

    } // namespace

    json ScriptGraph::ToJson() const {
        json doc = json::object();
        doc["format"] = kBlueprintFormat;
        doc["version"] = 1;
        doc["name"] = name;

        json jn = json::array();
        for (const GraphNode& n : nodes) {
            json o = json::object();
            o["id"] = n.id;
            o["type"] = n.type;
            o["x"] = n.x;
            o["y"] = n.y;
            if (!n.lead.empty())    o["lead"] = n.lead;
            if (!n.trail.empty())   o["trail"] = n.trail;
            if (!n.raw.empty()) { o["raw"] = n.raw; o["rawHash"] = n.rawHash; }
            if (n.bare)             o["bare"] = true;
            if (!n.values.empty()) {
                json vals = json::object();
                for (const auto& [k, v] : n.values) vals[k] = v;
                o["values"] = std::move(vals);
            }
            jn.push_back(std::move(o));
        }
        doc["nodes"] = std::move(jn);

        json jl = json::array();
        for (const GraphLink& l : links) {
            json o = json::object();
            o["from"] = l.from; o["fromPin"] = l.fromPin;
            o["to"] = l.to;     o["toPin"] = l.toPin;
            jl.push_back(std::move(o));
        }
        doc["links"] = std::move(jl);
        return doc;
    }

    bool ScriptGraph::FromJson(const json& doc, ScriptGraph& out, std::string* error, std::vector<std::string>* warnings) {
        auto warn = [&](const std::string& m) { if (warnings) warnings->push_back(m); };

        if (!doc.is_object() || GetString(doc, "format", "") != kBlueprintFormat) {
            if (error) *error = "not a SAGE blueprint file";
            return false;
        }
        if (GetNumber(doc, "version", 1) > 1) warn("This blueprint was saved by a newer editor; some of it may be lost when you save.");

        ScriptGraph g;
        g.name = GetString(doc, "name", "NewScript");

        int maxId = 0;
        if (const auto it = doc.find("nodes"); it != doc.end() && it->is_array()) {
            for (const json& o : *it) {
                if (!o.is_object()) continue;
                GraphNode n;
                n.id = static_cast<int>(GetNumber(o, "id", 0));
                n.type = GetString(o, "type", "");
                n.x = static_cast<float>(GetNumber(o, "x", 0.0));
                n.y = static_cast<float>(GetNumber(o, "y", 0.0));
                if (n.id <= 0 || n.type.empty() || g.Find(n.id)) { warn("Skipped a node with a missing or repeated id."); continue; }

                n.lead = GetString(o, "lead", "");
                n.trail = GetString(o, "trail", "");
                n.raw = GetString(o, "raw", "");
                n.rawHash = GetString(o, "rawHash", "");
                n.bare = o.contains("bare") && o["bare"].is_boolean() && o["bare"].get<bool>();
                if (const auto vt = o.find("values"); vt != o.end() && vt->is_object())
                    for (const auto& [k, v] : vt->items()) n.values[k] = v;

                if (!FindNodeDesc(n.type)) warn("Unknown node type '" + n.type + "' (kept as is, but the script will not generate).");
                maxId = std::max(maxId, n.id);
                g.nodes.push_back(std::move(n));
            }
        }
        g.m_nextId = maxId + 1;

        if (const auto it = doc.find("links"); it != doc.end() && it->is_array()) {
            for (const json& o : *it) {
                if (!o.is_object()) continue;
                const int from = static_cast<int>(GetNumber(o, "from", 0));
                const int to = static_cast<int>(GetNumber(o, "to", 0));
                const std::string fromPin = GetString(o, "fromPin", "");
                const std::string toPin = GetString(o, "toPin", "");

                const GraphNode* a = g.Find(from);
                const GraphNode* b = g.Find(to);
                if (!a || !b) { warn("Dropped a link to a node that does not exist."); continue; }

                if (!FindNodeDesc(a->type) || !FindNodeDesc(b->type)) {   // unknown node: keep the link so a save does not lose it
                    g.links.push_back({ from, fromPin, to, toPin });
                    continue;
                }
                std::string why;
                if (!g.Connect(from, fromPin, to, toPin, &why)) warn("Dropped an invalid link: " + why);
            }
        }

        out = std::move(g);
        return true;
    }

    // ============================================================================================================
    //  Starters
    // ============================================================================================================
    ScriptGraph ScriptGraph::MakeEmpty(const std::string& name) {
        ScriptGraph g;
        g.name = name;
        g.AddNode("Event.Update", 60.0f, 50.0f);
        return g;
    }

    ScriptGraph ScriptGraph::MakeJumpExample(const std::string& name) {
        ScriptGraph g;
        g.name = name;
        const int update = g.AddNode("Event.Update", 30.0f, 40.0f);
        const int branch = g.AddNode("Flow.If", 290.0f, 40.0f);
        const int key = g.AddNode("Input.Pressed", 30.0f, 170.0f);
        const int jump = g.AddNode("Physics.AddVelocity", 540.0f, 40.0f);
        const int shake = g.AddNode("Input.Rumble", 790.0f, 40.0f);

        g.SetValue(key, "key", "Space");
        g.SetValue(jump, "x", 0.0);
        g.SetValue(jump, "y", 12.0);
        g.SetValue(shake, "strength", 0.4);
        g.SetValue(shake, "seconds", 0.1);

        g.Connect(update, "then", branch, kFlowInPin);
        g.Connect(key, "value", branch, "Condition");
        g.Connect(branch, "True", jump, kFlowInPin);
        g.Connect(jump, "then", shake, kFlowInPin);
        return g;
    }

    // ============================================================================================================
    //  C# generation
    // ============================================================================================================
    std::string ScriptGraph::ClassNameFor(const std::string& name) {
        std::string s;
        for (const char ch : name) {
            const unsigned char c = static_cast<unsigned char>(ch);
            if (std::isalnum(c) && c < 0x80) s += ch;
            else if (c == '_')               s += '_';
            else                             s += '_';   // spaces, dashes, symbols, non-ASCII: keep the identifier plain
        }
        if (s.empty()) return "NewScript";
        if (std::isdigit(static_cast<unsigned char>(s[0]))) s.insert(s.begin(), '_');

        static const std::set<std::string> reserved = {
            "abstract", "as", "base", "bool", "break", "byte", "case", "catch", "char", "checked", "class", "const", "continue",
            "decimal", "default", "delegate", "do", "double", "else", "enum", "event", "explicit", "extern", "false", "finally",
            "fixed", "float", "for", "foreach", "goto", "if", "implicit", "in", "int", "interface", "internal", "is", "lock",
            "long", "namespace", "new", "null", "object", "operator", "out", "override", "params", "private", "protected",
            "public", "readonly", "ref", "return", "sbyte", "sealed", "short", "sizeof", "stackalloc", "static", "string",
            "struct", "switch", "this", "throw", "true", "try", "typeof", "uint", "ulong", "unchecked", "unsafe", "ushort",
            "using", "virtual", "void", "volatile", "while",
            // names that would clash with the engine's own types
            "Script", "Api", "Actions", "Entity", "Native", "BodyType", "Blueprint" };
        if (reserved.count(s)) s += "Script";
        return s;
    }

    namespace {

        std::string FormatFloat(double v, bool forceSuffix) {
            if (!std::isfinite(v)) v = 0.0;
            char buf[48];
            std::snprintf(buf, sizeof(buf), "%.6g", v);
            std::string s = buf;
            std::replace(s.begin(), s.end(), ',', '.');   // a locale with a decimal comma must not leak into C#
            const bool real = s.find_first_of(".eE") != std::string::npos;
            if (real || forceSuffix) s += 'f';
            return s;
        }

        std::string FormatString(const std::string& text) {
            std::string r = "\"";
            for (const char ch : text) {
                switch (ch) {
                case '"':  r += "\\\""; break;
                case '\\': r += "\\\\"; break;
                case '\n': r += "\\n";  break;
                case '\r': r += "\\r";  break;
                case '\t': r += "\\t";  break;
                default:
                    if (static_cast<unsigned char>(ch) < 0x20) {
                        char buf[8];
                        std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(static_cast<unsigned char>(ch)));
                        r += buf;
                    }
                    else {
                        r += ch;
                    }
                }
            }
            r += '"';
            return r;
        }

        bool IsBlank(char c) { return c == ' ' || c == '\t'; }

        // A comment after a statement: as typed (with its leading spaces) when read from code, one space otherwise.
        std::string TrailText(const std::string& trail) {
            if (trail.empty()) return "";
            return IsBlank(trail.front()) ? trail : " " + trail;
        }

        std::vector<std::string> SplitLines(const std::string& text) {
            std::vector<std::string> v;
            if (text.empty()) return v;
            size_t at = 0;
            while (at <= text.size()) {
                const size_t nl = text.find('\n', at);
                std::string line = text.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                v.push_back(std::move(line));
                if (nl == std::string::npos) break;
                at = nl + 1;
            }
            return v;
        }

        // "(a > b)" -> "a > b" (only when the first '(' closes at the very end).
        std::string StripOuterParens(const std::string& s) {
            if (s.size() < 2 || s.front() != '(' || s.back() != ')') return s;
            int depth = 0;
            bool inString = false;
            for (size_t i = 0; i < s.size(); ++i) {
                const char c = s[i];
                if (inString) {
                    if (c == '\\') ++i;
                    else if (c == '"') inString = false;
                    continue;
                }
                if (c == '"') inString = true;
                else if (c == '(') ++depth;
                else if (c == ')') {
                    --depth;
                    if (depth == 0 && i + 1 < s.size()) return s;   // closed early: "(a) && (b)"
                }
            }
            return s.substr(1, s.size() - 2);
        }

        class Generator {
        public:
            explicit Generator(const ScriptGraph& graph) : g(graph) {}

            GeneratedCode Run() {
                const std::string cls = ScriptGraph::ClassNameFor(g.name);

                Add(0, "// <auto-generated/>", {});
                Add(0, "// Generated from Blueprints/" + g.name + ".blueprint by the SAGE Scripting panel. Changes made here are overwritten:", {});
                Add(0, "// edit the blueprint in Visual Scripting instead. Your own code for this script lives in " + g.name + ".cs.", {});
                Add(0, "public sealed partial class " + cls + " : Script", {});
                Add(0, "{", {});

                bool firstMethod = true;
                for (const char* eventType : { "Event.Start", "Event.Update", "Event.FixedUpdate", "Event.Draw", "Event.End" }) {
                    std::vector<const GraphNode*> events;
                    for (const GraphNode& n : g.nodes) if (n.type == eventType) events.push_back(&n);
                    if (events.empty()) continue;
                    std::sort(events.begin(), events.end(), [](const GraphNode* a, const GraphNode* b) {
                        return a->y != b->y ? a->y < b->y : a->x < b->x;
                        });

                    const NodeDesc* desc = FindNodeDesc(eventType);
                    const size_t mark = lines.size();
                    if (!firstMethod) Add(0, "", {});
                    const size_t methodStart = lines.size();
                    // Blueprint_Update: the runtime calls it first, then the Update in the hand-written half.
                    Add(1, "void Blueprint_" + desc->emit + "()", {});
                    Add(1, "{", {});
                    const size_t bodyStart = lines.size();

                    locals.clear();
                    localNames.clear();
                    for (size_t i = 0; i < events.size(); ++i) {
                        if (i > 0) Warn(events[i]->id, "Another " + desc->title + " event exists: this one runs after the first.");
                        emitted.insert(events[i]->id);
                        EmitFlows(g.FlowTargets(events[i]->id, "then"), 2);
                    }

                    // trailing comments of the method (kept on the event node when the script was read)
                    for (const GraphNode* e : events)
                        for (const std::string& tl : SplitLines(e->trail)) Add(2, tl == " " ? std::string() : tl, { e->id });

                    if (lines.size() == bodyStart) {   // nothing connected: no method (but ScriptSource still knows the event exists)
                        out.bodies[desc->emit] = {};
                        lines.resize(mark);
                        lineNodes.resize(mark);
                        continue;
                    }
                    // Values used more than once (or that change every time they are asked) are computed once, at the top.
                    size_t at = bodyStart;
                    for (const Local& local : locals) {
                        lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(at), std::string(8, ' ') + "var " + local.name + " = " + local.expr + ";");
                        lineNodes.insert(lineNodes.begin() + static_cast<std::ptrdiff_t>(at), WithUsed(local.node, local.used));
                        ++at;
                    }
                    {
                        GeneratedCode::Body& body = out.bodies[desc->emit];
                        for (size_t li = bodyStart; li < lines.size(); ++li) {
                            body.lines.push_back(lines[li]);
                            for (const int id : lineNodes[li]) body.nodeLines[id].push_back(static_cast<int>(li - bodyStart));
                        }
                    }
                    Add(1, "}", {});
                    for (const GraphNode* e : events) lineNodes[methodStart].push_back(e->id);   // selecting the event lights up the signature
                    firstMethod = false;
                }
                Add(0, "}", {});

                for (const GraphNode& n : g.nodes) {
                    const NodeDesc* d = FindNodeDesc(n.type);
                    if (!d) { Error(n.id, "Unknown node type '" + n.type + "'."); continue; }
                    if ((d->kind == NodeKind::Action || d->kind == NodeKind::Flow) && !emitted.count(n.id))
                        Warn(n.id, "Not connected to an event, so it never runs.");
                }

                for (size_t i = 0; i < lines.size(); ++i) {
                    out.text += lines[i];
                    out.text += '\n';
                    for (const int id : lineNodes[i]) {
                        std::vector<int>& v = out.nodeLines[id];
                        if (v.empty() || v.back() != static_cast<int>(i)) v.push_back(static_cast<int>(i));
                    }
                }
                return std::move(out);
            }

        private:
            // A value that is computed once per event run and kept in a local.
            struct Local { int node = 0; std::string name, expr; std::vector<int> used; };

            void Add(int indent, const std::string& text, std::vector<int> nodes) {
                lines.push_back(text.empty() ? std::string() : std::string(static_cast<size_t>(indent) * 4, ' ') + text);
                lineNodes.push_back(std::move(nodes));
            }

            void Warn(int node, std::string m) { out.diagnostics.push_back({ Diagnostic::Severity::Warning, node, std::move(m) }); }
            void Error(int node, std::string m) { out.diagnostics.push_back({ Diagnostic::Severity::Error, node, std::move(m) }); }

            static std::vector<int> WithUsed(int node, const std::vector<int>& used) {
                std::vector<int> v = { node };
                v.insert(v.end(), used.begin(), used.end());
                return v;
            }

            std::string Literal(const PinDesc& pin, const GraphNode& node, bool force) const {
                const json v = g.GetValue(node, pin);
                if (IsExprValue(v)) return v["expr"].get<std::string>();
                if (pin.rawText && v.is_string()) return v.get<std::string>();
                switch (pin.type) {
                case PinType::Bool:   return v.get<bool>() ? "true" : "false";
                case PinType::Int:    return std::to_string(static_cast<long long>(std::llround(v.get<double>())));
                case PinType::String: return FormatString(v.get<std::string>());
                default:              return FormatFloat(v.get<double>(), force);
                }
            }

            std::string InputExpr(const GraphNode& node, const PinDesc& pin, bool force, std::vector<int>& used, int depth) {
                if (const GraphLink* link = g.LinkIntoInput(node.id, pin.name)) {
                    const GraphNode* src = g.Find(link->from);
                    const NodeDesc* sd = src ? FindNodeDesc(src->type) : nullptr;
                    if (!sd || sd->kind != NodeKind::Value) {
                        Error(node.id, "'" + pin.name + "' is connected to something that does not return a value.");
                        return Literal(pin, node, force);
                    }
                    if (depth > 40) {
                        Error(node.id, "Values are nested too deeply.");
                        return Literal(pin, node, force);
                    }
                    used.push_back(src->id);
                    if (NeedsLocal(*src, *sd)) return LocalFor(*src, *sd, depth + 1);
                    return Fill(*src, *sd, used, depth + 1);
                }
                return Literal(pin, node, force);
            }

            // Several consumers or an impure node: compute it once so every use sees the same value.
            bool NeedsLocal(const GraphNode& src, const NodeDesc& desc) const {
                if (desc.kind != NodeKind::Value) return false;
                if (!desc.pure) return true;
                int consumers = 0;
                for (const GraphLink& l : g.links) if (l.from == src.id) ++consumers;
                return consumers > 1;
            }

            std::string LocalFor(const GraphNode& src, const NodeDesc& desc, int depth) {
                if (const auto it = localNames.find(src.id); it != localNames.end()) return it->second;
                Local local;
                local.node = src.id;
                local.expr = StripOuterParens(Fill(src, desc, local.used, depth));   // its own inputs are registered first
                std::string base;
                for (const char c : desc.title) if (std::isalnum(static_cast<unsigned char>(c)) && static_cast<unsigned char>(c) < 0x80) base += c;
                if (base.empty()) base = "value";
                base[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(base[0])));
                local.name = base + "_" + std::to_string(src.id);
                localNames[src.id] = local.name;
                locals.push_back(std::move(local));
                return locals.back().name;
            }

            // Everything a flow output leads to, top to bottom.
            void EmitFlows(const std::vector<int>& targets, int indent) {
                for (const int t : targets) EmitChain(t, indent);
            }

            std::string Fill(const GraphNode& node, const NodeDesc& desc, std::vector<int>& used, int depth, const std::string& templateOverride = std::string()) {
                std::string res;
                const std::string& t = templateOverride.empty() ? desc.emit : templateOverride;
                for (size_t i = 0; i < t.size();) {
                    if (t[i] == '{') {
                        const size_t j = t.find('}', i);
                        if (j != std::string::npos) {
                            std::string token = t.substr(i + 1, j - i - 1);
                            bool force = false;
                            if (const size_t c = token.find(':'); c != std::string::npos) {
                                force = token.substr(c + 1) == "f";
                                token = token.substr(0, c);
                            }
                            if (const PinDesc* p = FindInput(desc, token)) {
                                res += InputExpr(node, *p, force, used, depth);
                                i = j + 1;
                                continue;
                            }
                        }
                    }
                    res += t[i++];
                }
                return res;
            }

            // "if (...) { ... } else { ... }". 'prefix' is "else " when this If is the only thing inside an else, which is written as
            // "else if" so a chain you wrote as else-if comes back as else-if.
            void EmitIf(const GraphNode& node, int indent, const std::string& prefix, bool writeLead) {
                const NodeDesc* desc = FindNodeDesc(node.type);
                std::vector<int> used;
                const PinDesc& condPin = desc->inputs.front();
                const std::string cond = StripOuterParens(InputExpr(node, condPin, false, used, 0));
                const std::vector<int> t = g.FlowTargets(node.id, "True");
                const std::vector<int> f = g.FlowTargets(node.id, "False");

                if (writeLead) for (const std::string& ll : SplitLines(node.lead)) Add(indent, ll == " " ? std::string() : ll, { node.id });
                if (t.empty() && !f.empty()) Add(indent, prefix + "if (!(" + cond + "))" + TrailText(node.trail), WithUsed(node.id, used));
                else                         Add(indent, prefix + "if (" + cond + ")" + TrailText(node.trail), WithUsed(node.id, used));
                const size_t headerAt = lines.size() - 1;
                Add(indent, "{", { node.id });
                EmitFlows(t.empty() ? f : t, indent + 1);
                Add(indent, "}", { node.id });
                if (node.bare && (t.empty() || f.empty()) && node.trail.empty() && prefix.empty()) CollapseBody(headerAt);
                if (!t.empty() && !f.empty()) {
                    const GraphNode* only = f.size() == 1 ? g.Find(f[0]) : nullptr;
                    if (only && only->type == "Flow.If" && only->lead.empty() && std::find(stack.begin(), stack.end(), only->id) == stack.end()) {
                        stack.push_back(only->id);
                        emitted.insert(only->id);
                        EmitIf(*only, indent, "else ", false);
                        stack.pop_back();
                    }
                    else {
                        Add(indent, "else", { node.id });
                        Add(indent, "{", { node.id });
                        EmitFlows(f, indent + 1);
                        Add(indent, "}", { node.id });
                    }
                }
            }

            // "for (int i = 0; i < 10; i++) { ... }" and "while (...) { ... }"
            void EmitLoop(const GraphNode& node, const NodeDesc& desc, int indent) {
                std::vector<int> used;
                for (const std::string& ll : SplitLines(node.lead)) Add(indent, ll == " " ? std::string() : ll, { node.id });
                std::string head;
                if (node.type == "Flow.While") {
                    head = "while (" + StripOuterParens(InputExpr(node, desc.inputs.front(), false, used, 0)) + ")";
                }
                else {
                    const std::string counter = Fill(node, desc, used, 0, "{counter}");
                    const std::string from = Fill(node, desc, used, 0, "{start}");
                    const std::string to = Fill(node, desc, used, 0, "{end}");
                    head = "for (int " + counter + " = " + from + "; " + counter + " < " + to + "; " + counter + "++)";
                }
                Add(indent, head + TrailText(node.trail), WithUsed(node.id, used));
                const size_t headerAt = lines.size() - 1;
                Add(indent, "{", { node.id });
                EmitFlows(g.FlowTargets(node.id, "Body"), indent + 1);
                Add(indent, "}", { node.id });
                if (node.bare && node.trail.empty()) CollapseBody(headerAt);
            }

            // "if (x)" + { + one line + } -> "if (x) one line;" (only when the body really is one plain line)
            void CollapseBody(size_t headerAt) {
                if (lines.size() != headerAt + 4) return;
                std::string body = lines[headerAt + 2];
                size_t first = 0;
                while (first < body.size() && body[first] == ' ') ++first;
                body.erase(0, first);
                if (body.empty() || body.find("//") != std::string::npos || body.back() != ';') return;
                lines[headerAt] += " " + body;
                for (const int id : lineNodes[headerAt + 2]) lineNodes[headerAt].push_back(id);
                lines.resize(headerAt + 1);
                lineNodes.resize(headerAt + 1);
            }

            void EmitChain(int start, int indent) {
                size_t pushed = 0;
                int cur = start;
                while (cur != 0) {
                    const GraphNode* node = g.Find(cur);
                    if (!node) break;
                    const NodeDesc* desc = FindNodeDesc(node->type);
                    if (!desc) { Error(cur, "Unknown node type '" + node->type + "'."); Add(indent, "// unknown node: " + node->type, { cur }); break; }
                    if (std::find(stack.begin(), stack.end(), cur) != stack.end()) { Error(cur, "The flow loops back to this node."); break; }

                    stack.push_back(cur);
                    ++pushed;
                    emitted.insert(cur);

                    if (desc->kind == NodeKind::Flow) {
                        if (node->type == "Flow.For" || node->type == "Flow.While") EmitLoop(*node, *desc, indent);
                        else                                                          EmitIf(*node, indent, "", true);
                        break;   // nothing continues after an If or a loop: its branches already ran their own chains
                    }

                    std::vector<int> used;
                    for (const std::string& ll : SplitLines(node->lead)) Add(indent, ll == " " ? std::string() : ll, { cur });
                    if (node->type == "Code.Statement") {
                        // your own code, exactly as written (all its lines)
                        const PinDesc* codePin = FindInput(*desc, "code");
                        const json cv = codePin ? g.GetValue(*node, *codePin) : json("");
                        const std::string codeText = cv.is_string() ? cv.get<std::string>() : std::string();
                        std::vector<std::string> codeLines = SplitLines(codeText);
                        if (codeLines.empty()) codeLines.push_back("");
                        for (size_t ci = 0; ci < codeLines.size(); ++ci)
                            Add(indent, codeLines[ci] + (ci + 1 == codeLines.size() ? TrailText(node->trail) : std::string()), { cur });
                    }
                    else {
                        const std::string stmt = Fill(*node, *desc, used, 0);
                        // A statement that still reads the same as when it was read from the code keeps the way you wrote it.
                        std::string text = stmt + ";";
                        if (!node->raw.empty() && HashText(text) == node->rawHash) text = node->raw;
                        Add(indent, text + TrailText(node->trail), WithUsed(cur, used));
                    }

                    const std::vector<int> next = g.FlowTargets(cur, "then");
                    if (next.size() == 1) { cur = next[0]; continue; }
                    EmitFlows(next, indent);   // several: each runs in turn, top to bottom (none: the chain ends)
                    break;
                }
                for (size_t i = 0; i < pushed; ++i) stack.pop_back();
            }

            const ScriptGraph& g;
            GeneratedCode out;
            std::vector<std::string>      lines;
            std::vector<std::vector<int>> lineNodes;
            std::set<int>                 emitted;
            std::vector<int>              stack;
            std::vector<Local>            locals;       // of the event being generated
            std::map<int, std::string>    localNames;
        };

    } // namespace

    GeneratedCode ScriptGraph::GenerateCSharp() const {
        return Generator(*this).Run();
    }

} // namespace Sage