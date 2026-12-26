#pragma once
#include <Arduino.h>
#include <vector>

// On-device AI agent with MCP-style tool calling.
// Talks to any OpenAI-compatible chat-completions endpoint (OpenAI,
// OpenRouter, local gateways). The agent is given a strict tool surface —
// the same radio operations the dashboard exposes — and a physics-aware
// system prompt (RF propagation, spectral analysis, waveform theory).
// Tool results are fed back for up to SF_AI_MAX_TOOL_ROUNDS rounds.
// If the API is unreachable the firmware degrades gracefully: the
// dashboard keeps working with on-device heuristics (see dsp::classify*).
class AiAgent {
 public:
  struct Result {
    bool ok = false;
    String text;        // final natural-language answer
    String error;       // set when ok==false
    int toolRounds = 0;
  };
  // Ask the agent about the current RF environment. `contextJson` is a
  // compact summary of the latest scan/classification fed as context.
  Result ask(const String& question, const String& contextJson);
  bool configured() const;
  String statusJson();
};
