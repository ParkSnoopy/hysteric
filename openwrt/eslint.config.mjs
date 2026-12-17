export default [
    {
        files: ['**/luci-static/resources/**/*.js'],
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
            curly: 'error',
            eqeqeq: 'error',
            'no-const-assign': 'error',
            'no-dupe-keys': 'error',
            'no-fallthrough': 'error',
            'no-global-assign': 'error',
            'no-implicit-globals': 'error',
            'no-multi-assign': 'error',
            'no-redeclare': 'error',
            'no-shadow': 'error',
            'no-undef': 'error',
            'no-unreachable': 'error',
            'no-unused-vars': 'error',
            'no-var': 'error',
            'prefer-const': 'error'
        }
    }
];
