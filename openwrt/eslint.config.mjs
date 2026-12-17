import js from '@eslint/js';
import { defineConfig } from 'eslint/config';
import dom from 'eslint-plugin-no-unsanitized';
import security from 'eslint-plugin-security';
import sonarjs from 'eslint-plugin-sonarjs';
import acl from './luci-app-hysteric/usr/share/rpcd/acl.d/luci-app-hysteric.json' with { type: 'json' };

// Require literal commands that match the permissions shipped with the view.
const { read, write } = acl['luci-app-hysteric'];
const commands = { ...read.file, ...write.file };
const serviceOnly = {
    create(context) {
        return {
            'Identifier[name="fs"]'(node) {
                const member = node.parent;
                const call = member.parent;
                const [path, args] = call?.arguments ?? [];
                const action = args?.elements?.[0];
                if (
                    member.object === node &&
                    !member.computed &&
                    member.property.name === 'exec' &&
                    call.type === 'CallExpression' &&
                    call.callee === member &&
                    call.arguments.length === 2 &&
                    path.type === 'Literal' &&
                    args.type === 'ArrayExpression' &&
                    args.elements.length === 1 &&
                    action?.type === 'Literal' &&
                    commands[`${path.value} ${action.value}`]?.includes('exec')
                ) {
                    return;
                }
                context.report({ node, message: 'Use a literal fs.exec call allowed by rpcd.' });
            }
        };
    }
};

export default defineConfig([
    {
        files: ['luci-app-hysteric/**/*.js'],
        extends: [js.configs.recommended, dom.configs.recommended, sonarjs.configs.recommended],
        linterOptions: { noInlineConfig: true },
        plugins: { security, luci: { rules: { 'service-only': serviceOnly } } },
        languageOptions: {
            // LuCI wraps views in a function and injects the required modules.
            sourceType: 'script',
            parserOptions: { ecmaFeatures: { globalReturn: true } },
            globals: {
                _: 'readonly',
                E: 'readonly',
                form: 'readonly',
                fs: 'readonly',
                poll: 'readonly',
                ui: 'readonly',
                view: 'readonly',
                widgets: 'readonly',
                window: 'readonly'
            }
        },
        rules: {
            ...Object.fromEntries(
                Object.keys(security.rules).map((id) => [`security/${id}`, 'error'])
            ),
            'luci/service-only': 'error',
            curly: 'error',
            eqeqeq: 'error',
            'no-console': 'error',
            'no-eval': 'error',
            'no-implicit-globals': 'error',
            'no-implied-eval': 'error',
            'no-multi-assign': 'error',
            'no-new-func': 'error',
            'no-proto': 'error',
            'no-restricted-properties': [
                'error',
                { property: 'console', message: 'Do not log router configuration.' },
                { property: 'localStorage' },
                { property: 'sessionStorage' }
            ],
            'no-script-url': 'error',
            'no-shadow': 'error',
            'no-var': 'error',
            'prefer-const': 'error'
        }
    }
]);
