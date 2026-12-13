### ollama-c-lient-v0.1.1 Under-Dev/Testing
#### date:
#### severity: low
#### improvements:
- added 'prompt_eval_cached_count' to '--show-response-info'
#### new-features:
- '--add-context' (_experimental_) stdouts a string with context format. Usage: [assistant-msg] | ./ollama-c-lient --add-context "[user-msg]". V.gr.: echo "$(cat document.txt)" | ./ollama-c-lient --add-context "CONTEXT document.txt" >> context.ocl. This is an ad-hoc experimental way to "attach" context and is under reviewing.

### ollama-c-lient-v0.1.0
#### date: 2026/06/28
#### severity: low
#### improvements:
- '--show-models' sorts the output

### ollama-c-lient-v0.0.9
#### date: 2026/05/03
#### severity: low
#### new-features:
- added parameter: '--num-predict'
#### improvements:
- '--no-think' was replaced by '--think' to allow setting the thinking-level of the model (true, false, low, medium, high, max). V.gr. '--think high'. For legacy, '--no-think' won't be descoped in this release.

### ollama-c-lient-v0.0.8
#### date: 2026/03/20
#### severity: medium
#### improvements:
- '--stdout-json', now, also works for '--show-models'
- in case of signal exception, stderr is written (except for 'Interactive' signals)
- enhanced resilience when wrong server messages are received.
#### bugs-fixed:
- fixed not returning when receiving data timeout
- fixed not catching connections exceptions
#### others:
- minor changes, optimizations and code cleaned up

### ollama-c-lient-v0.0.7
#### date: 2026/02/18
#### severity: low
#### bugs-fixed:
- fixed missing models when '--show-models'
- fixed parsing 'eval_count' for Cloud models

### ollama-c-lient-v0.0.6
#### date: 20260215
#### severity: low
#### bugs-fixed:
- fixed chunked output
- fixed catching SSL connection errors
#### others:
- more descriptive SSL errors
- minor changes, optimizations and code cleaned up

### ollama-c-lient-v0.0.5
#### date: 2026/02/11
#### severity: low
#### bugs-fixed:
- fixed parsing '\f'
- fixed parsing token '\\\\"'

### ollama-c-lient-v0.0.4
#### date: 2025/09/28
#### severity: low
#### bugs-fixed:
- fixed tools in json format
- fixed showing response when set --stdout-parsed && --stdout-json 
#### others:
- '--show-loading-model' removed
- '--show-response-info' write in stderr

### ollama-c-lient-v0.0.3
#### date: 2025/09/25
#### severity: low
#### bugs-fixed:
- fixed mis-assigned realloc(), potential buffer overflow
- fixed 'keep alive' value when requests
- fixed un-inclusion of message as context when first interaction was created
#### new-features:
- added parameter: '--api-key'
- added parameter: '--tools-file'
- added parameter: '--execute-tools'
- added parameter: '--stdout-buffer-size'. Set the minimum char length of the stream before starting stdout
- added parameter: '--exclude-chars'. It sets the chars to be excluded from response (vgr. --exclude-chars '*-_'). At the moment chars with escape sequence are not supported
#### improvements:
- color format validation
- '--max-msgs-ctx' == 0, save the interaction into context file
#### others:
- fixed OCL_VERSION define error
- added compatibility with Ollama Cloud ([Ollama v0.12.0 changes](https://github.com/ollama/ollama/releases/tag/v0.12.0)) (1) (2)
- '--show-loading-models' de-scoped (for this update, and for legacy, no errors arises in case of its inclusion)
- potential memory leak fixed
- minor changes & code cleaned up

(1) for some reason, models other than gpt don't support 'system' role, returning: "upstream error". Assumed by now that this is not intentional and will be fixed in future Ollama updates. 

(2) for some reason, the responses don't included: 'load_duration', 'prompt_eval_duration', nor 'eval_duration'. Therefore, 'Tokens per sec.' = inf (set to 0).

### ollama-c-lient-v0.0.2
#### date: 2025/09/04
#### severity: medium
#### bugs-fixed:
- fixed --response-speed when --stdout-parsed wasn't set
- fixed program blocking when --response-speed < 0
- fixed showing thoughts when --stdout-chunked was set, and --show-thoughts was not
#### new-features:
- added parameter: --no-think. Alignment with [Ollama v0.9.0 changes](https://github.com/ollama/ollama/releases/tag/v0.9.0)
- added parameters: --repeat-last-n, --repeat-penalty, --top-k, --top-p, --min-p
- added parameter: --stdout-json
#### improvements:
- --stdout-chunked sets --stdout-parsed, as well
#### others:
- potential memory leak fixed

### ollama-c-lient-v0.0.1
#### date: 2025/05/18
#### severity: N/A
#### bugs-fixed:
- N/A
#### new-features:
- N/A
#### improvements:
- N/A
#### others:
- N/A
